# Fica ouvindo a placa e grava cada mensagem em CSV.
# Deixe este programa aberto enquanto o teste estiver rodando.
#
# Configuracao: copie .env.example para .env e preencha a senha.
# O .env nao vai para o git.

import csv
import json
import os
import time
from datetime import datetime, timezone

import paho.mqtt.client as mqtt
from dotenv import load_dotenv

AQUI = os.path.dirname(os.path.abspath(__file__))
load_dotenv(os.path.join(AQUI, ".env"))

HOST = os.environ.get("MQTT_HOST", "192.168.4.1")
PORT = int(os.environ.get("MQTT_PORT", "1883"))
USER = os.environ.get("MQTT_USER", "dashboard")
PASSWORD = os.environ.get("MQTT_PASSWORD", "")
# As amostras brutas chegam 10 vezes por segundo (uns 20 MB por hora).
# So grave quando precisar delas para os graficos de um ensaio.
GRAVAR_BRUTO = os.environ.get("SAVE_RAW", "0") == "1"

PASTA = os.path.join(AQUI, "dados")
ARQUIVO_MENSAGENS = os.path.join(PASTA, "mensagens.csv")
ARQUIVO_EVENTOS = os.path.join(PASTA, "eventos.csv")
ARQUIVO_BRUTO = os.path.join(PASTA, "bruto.csv")

CAMPOS_MENSAGENS = ["recebido_em", "topico", "tipo", "aparelho", "texto"]
CAMPOS_BRUTO = ["recebido_em", "aparelho", "texto"]
CAMPOS_EVENTOS = [
    "recebido_em",
    "aparelho",
    "event_id",
    "state",
    "device_uptime_ms",
    "accel_peak_g",
    "post_impact_motion_g",
    "gyro_peak_dps",
    "still_ratio",
    "algorithm_version",
    "texto",
]


def agora():
    # Milissegundos: a latencia na rede local e de dezenas de ms.
    hora = datetime.now(timezone.utc).isoformat(timespec="milliseconds")
    return hora.replace("+00:00", "Z")


def garantir_csv(caminho, campos):
    os.makedirs(PASTA, exist_ok=True)
    if os.path.exists(caminho):
        with open(caminho, newline="", encoding="utf-8") as arquivo:
            cabecalho = next(csv.reader(arquivo), None)
        if cabecalho == campos:
            return
        # Colunas de uma versao antiga: guarda o arquivo e comeca um novo.
        antigo = caminho + "." + time.strftime("%Y%m%d-%H%M%S") + ".antigo"
        os.rename(caminho, antigo)
        print("Colunas mudaram. Arquivo antigo guardado em", antigo)
    with open(caminho, "w", newline="", encoding="utf-8") as arquivo:
        csv.DictWriter(arquivo, fieldnames=campos).writeheader()


def acrescentar(caminho, campos, linha):
    with open(caminho, "a", newline="", encoding="utf-8") as arquivo:
        csv.DictWriter(arquivo, fieldnames=campos).writerow(linha)
        arquivo.flush()


def eventos_ja_vistos():
    vistos = set()
    if not os.path.exists(ARQUIVO_EVENTOS):
        return vistos
    with open(ARQUIVO_EVENTOS, newline="", encoding="utf-8") as arquivo:
        for linha in csv.DictReader(arquivo):
            if linha.get("event_id"):
                vistos.add(linha["event_id"])
    return vistos


def partes_do_topico(topico):
    pedacos = topico.split("/")
    aparelho = pedacos[2] if len(pedacos) >= 3 else "desconhecido"
    tipo = pedacos[-1] if pedacos else "mensagem"
    return aparelho, tipo


def conectou(cliente, userdata, flags, reason_code, properties):
    falhou = getattr(reason_code, "is_failure", None)
    if falhou is None:
        falhou = reason_code != 0
    if falhou:
        print("A placa recusou a conexao:", reason_code)
        print("Confira MQTT_USER e MQTT_PASSWORD no arquivo .env.")
        cliente.disconnect()
        return
    userdata["quedas_seguidas"] = 0
    print("Conectado na placa. Esperando mensagens...")
    # Assinar de novo a cada conexao: e o que faz a volta apos uma queda.
    cliente.subscribe("iot/fall/#", qos=1)


def desconectou(cliente, userdata, flags, reason_code, properties):
    if userdata.get("saindo"):
        return
    userdata["quedas_seguidas"] += 1
    print(agora(), "Conexao caiu:", reason_code, "- tentando de novo...")
    if userdata["quedas_seguidas"] >= 3:
        # Este broker fecha a conexao sem responder quando a senha esta errada.
        print("Varias quedas seguidas. Confira usuario e senha no .env,")
        print("o Wi-Fi fall-broker e se a placa do broker esta ligada.")


def nao_conectou(cliente, userdata):
    print(agora(), "Nao consegui chegar na placa. Tentando de novo...")
    print("Confira o Wi-Fi fall-broker e se a placa esta ligada no USB.")


def chegou(cliente, userdata, msg):
    texto = msg.payload.decode("utf-8", errors="replace")
    aparelho, tipo = partes_do_topico(msg.topic)
    recebido = agora()

    if tipo == "status" and msg.retain:
        # Copia guardada pelo broker, entregue ao assinar. Pode ser antiga,
        # e contaria como "online" uma placa que ja saiu. O proximo status
        # de verdade chega em ate 5 s.
        return

    if tipo == "raw":
        # Fica fora de mensagens.csv para o painel continuar rapido.
        if GRAVAR_BRUTO:
            acrescentar(
                ARQUIVO_BRUTO,
                CAMPOS_BRUTO,
                {"recebido_em": recebido, "aparelho": aparelho, "texto": texto},
            )
        return

    print(recebido, msg.topic, texto)

    acrescentar(
        ARQUIVO_MENSAGENS,
        CAMPOS_MENSAGENS,
        {
            "recebido_em": recebido,
            "topico": msg.topic,
            "tipo": tipo,
            "aparelho": aparelho,
            "texto": texto,
        },
    )

    if tipo != "event":
        return

    try:
        dados = json.loads(texto)
    except json.JSONDecodeError:
        print("Evento sem JSON valido. Nao gravei na tabela de eventos.")
        return
    if not isinstance(dados, dict):
        print("Evento sem JSON valido. Nao gravei na tabela de eventos.")
        return

    event_id = str(dados.get("event_id", ""))
    if not event_id:
        print("Evento sem event_id. Nao gravei na tabela de eventos.")
        return
    if event_id in userdata["vistos"]:
        print("Evento repetido, ignorado:", event_id)
        return

    userdata["vistos"].add(event_id)
    acrescentar(
        ARQUIVO_EVENTOS,
        CAMPOS_EVENTOS,
        {
            "recebido_em": recebido,
            "aparelho": dados.get("device_id", aparelho),
            "event_id": event_id,
            "state": dados.get("state", ""),
            "device_uptime_ms": dados.get("device_uptime_ms", ""),
            "accel_peak_g": dados.get("accel_peak_g", ""),
            "post_impact_motion_g": dados.get("post_impact_motion_g", ""),
            "gyro_peak_dps": dados.get("gyro_peak_dps", ""),
            "still_ratio": dados.get("still_ratio", ""),
            "algorithm_version": dados.get("algorithm_version", ""),
            "texto": texto,
        },
    )


def main():
    if not PASSWORD:
        print("Falta a senha. Copie .env.example para .env e preencha MQTT_PASSWORD.")
        raise SystemExit(1)

    garantir_csv(ARQUIVO_MENSAGENS, CAMPOS_MENSAGENS)
    garantir_csv(ARQUIVO_EVENTOS, CAMPOS_EVENTOS)
    if GRAVAR_BRUTO:
        garantir_csv(ARQUIVO_BRUTO, CAMPOS_BRUTO)

    cliente = mqtt.Client(
        mqtt.CallbackAPIVersion.VERSION2,
        client_id="painel",
        protocol=mqtt.MQTTv311,
    )
    cliente.username_pw_set(USER, PASSWORD)
    estado = {"vistos": eventos_ja_vistos(), "quedas_seguidas": 0, "saindo": False}
    cliente.user_data_set(estado)
    cliente.on_connect = conectou
    cliente.on_disconnect = desconectou
    cliente.on_connect_fail = nao_conectou
    cliente.on_message = chegou
    # Se o broker cair, espera 1 s, 2 s, 4 s... ate 30 s entre as tentativas.
    cliente.reconnect_delay_set(min_delay=1, max_delay=30)

    print("Entrando em", HOST, "porta", PORT, "como", USER)
    print("O Mac precisa estar no Wi-Fi fall-broker. Ctrl+C para sair.")
    print("Amostras brutas:", "gravando em bruto.csv" if GRAVAR_BRUTO else "ignoradas")
    cliente.connect_async(HOST, PORT, 60)
    try:
        cliente.loop_forever(retry_first_connection=True)
    except KeyboardInterrupt:
        estado["saindo"] = True
        cliente.disconnect()
        print("Encerrado.")


if __name__ == "__main__":
    main()
