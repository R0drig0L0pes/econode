# ADR 0008 — Backlog da telemetria no cartão (store-and-forward)

Data: 15/11/2026

Substituído pelo ADR 0016 (especificação v2.0).

## Contexto
RNF2: a perda de Wi-Fi ou do broker não pode interromper a amostragem nem o registo, e o projeto destina-se
a locais com rede pouco fiável. Sem mais nada, as amostras produzidas durante uma falha não chegariam ao
servidor de telemetria.

## Decisão
- Se o broker não estiver ligado, a mensagem JSON vai para `/sdcard/backlog.txt` (uma por linha).
- Enquanto houver backlog, as mensagens novas também vão para o fim do ficheiro, para manter a ordem.
- Quando o broker volta, a tarefa de telemetria reenvia o backlog **por lotes de 20 linhas**, lidos
  com `storage_read_lines()` a partir de uma posição; o mutex do SPI nunca é mantido durante a rede.
- Cada lote usa QoS 1. Se uma publicação falhar a meio, o lote inteiro é reenviado mais tarde
  (QoS 1 já admite duplicados; o `seq` permite eliminá-los no destino).
- No fim, o ficheiro é apagado. Limite de 256 kB (≈ 1700 mensagens); acima disso as mensagens novas são descartadas e contadas. Todas as leituras continuam em `readings.csv`.
- O número de mensagens pendentes aparece no ecrã ("f:N") e na característica BLE de estado.

## Alternativas consideradas
- Outbox do esp-mqtt em RAM: perde-se num reinício e cresce sem limite.
- Descartar as amostras: contraria o objetivo de um nó para redes pouco fiáveis.
- Reenviar a partir de `readings.csv`: mistura o registo local com o estado do envio.

## Consequências
- Funcionalidade de inovação a demonstrar: desligar o hotspot, esperar, voltar a ligar e ver o MQTTX receber as mensagens atrasadas, com `ts` e `seq` originais.
- O cartão sofre uma escrita extra por amostra durante as falhas.
