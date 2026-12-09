# Mostra na tela o que o coletar.py gravou.
# Atualizar esta pagina nao abre outra conexao com a placa.

import json
import os

import pandas as pd
import plotly.express as px
import streamlit as st

PASTA = os.path.join(os.path.dirname(os.path.abspath(__file__)), "dados")
ARQUIVO_MENSAGENS = os.path.join(PASTA, "mensagens.csv")
ARQUIVO_EVENTOS = os.path.join(PASTA, "eventos.csv")

CHAVES_ACELERACAO = (
    "amag",
    "accel_mag_g",
    "magnitude_g",
    "magnitude",
    "accel_g",
    "g",
)

# A placa manda um status a cada 5 s. Sem status por este tempo = offline.
STATUS_VENCE_S = 15
# O grafico mostra so os ultimos minutos, para a tela continuar leve.
JANELA_GRAFICO_MIN = 10


def ler_csv(caminho):
    if not os.path.exists(caminho):
        return pd.DataFrame()
    try:
        return pd.read_csv(caminho)
    except pd.errors.EmptyDataError:
        return pd.DataFrame()
    except pd.errors.ParserError:
        return pd.DataFrame()


def aceleracao(texto):
    try:
        dados = json.loads(texto)
    except (TypeError, json.JSONDecodeError):
        return None
    if not isinstance(dados, dict):
        return None
    for chave in CHAVES_ACELERACAO:
        if chave in dados:
            try:
                return float(dados[chave])
            except (TypeError, ValueError):
                return None
    return None


def horas(coluna):
    return pd.to_datetime(coluna, utc=True, errors="coerce", format="ISO8601")


def estado_do_aparelho(mensagens):
    if mensagens.empty or "tipo" not in mensagens.columns:
        return "sem noticias"
    status = mensagens[mensagens["tipo"] == "status"]
    if status.empty:
        return "sem noticias"
    ultimo = status.iloc[-1]
    texto = str(ultimo["texto"]).strip()

    # A placa nao avisa quando cai (sem last will neste broker), entao
    # um status velho e tratado como offline.
    chegada = horas(pd.Series([ultimo["recebido_em"]])).iloc[0]
    if pd.notna(chegada):
        idade = (pd.Timestamp.now(tz="UTC") - chegada).total_seconds()
        if idade > STATUS_VENCE_S:
            return "offline"

    try:
        dados = json.loads(texto)
    except json.JSONDecodeError:
        dados = None
    if isinstance(dados, dict) and "online" in dados:
        return "online" if dados["online"] else "offline"
    minusculo = texto.lower()
    if "offline" in minusculo:
        return "offline"
    if "online" in minusculo:
        return "online"
    return minusculo


def desenhar():
    mensagens = ler_csv(ARQUIVO_MENSAGENS)
    eventos = ler_csv(ARQUIVO_EVENTOS)

    coluna1, coluna2, coluna3 = st.columns(3)
    coluna1.metric("Aparelho", estado_do_aparelho(mensagens))
    coluna2.metric("Mensagens", 0 if mensagens.empty else len(mensagens))
    coluna3.metric("Eventos", 0 if eventos.empty else len(eventos))

    if mensagens.empty:
        st.info("Ainda nao chegou nenhuma mensagem. Deixe o coletar.py aberto.")
        return

    serie = mensagens[mensagens["tipo"] == "telemetry"].copy()
    serie["recebido_em"] = horas(serie["recebido_em"])
    inicio = pd.Timestamp.now(tz="UTC") - pd.Timedelta(minutes=JANELA_GRAFICO_MIN)
    serie = serie[serie["recebido_em"] >= inicio]
    serie["aceleracao_g"] = serie["texto"].map(aceleracao)
    serie = serie.dropna(subset=["aceleracao_g"])
    if not serie.empty:
        st.subheader(f"Aceleracao recebida (ultimos {JANELA_GRAFICO_MIN} min)")
        figura = px.line(
            serie,
            x="recebido_em",
            y="aceleracao_g",
            labels={"recebido_em": "Chegada", "aceleracao_g": "g"},
        )
        st.plotly_chart(figura, width="stretch")
    else:
        st.caption("Nenhuma telemetria chegou nos ultimos minutos.")

    st.subheader("Eventos")
    if eventos.empty:
        st.write("Nenhum evento gravado.")
    else:
        st.dataframe(eventos, width="stretch", hide_index=True)

    st.subheader("Ultimas mensagens")
    st.dataframe(
        mensagens.tail(20).iloc[::-1],
        width="stretch",
        hide_index=True,
    )


st.set_page_config(page_title="Monitor de queda", layout="wide")
st.title("Monitor de queda")
st.caption("Os dados vem dos CSV. Esta tela nao fala direto com a placa.")

desenhar = st.fragment(run_every="2s")(desenhar)
desenhar()
