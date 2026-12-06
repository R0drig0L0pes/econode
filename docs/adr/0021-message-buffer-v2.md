# ADR 0021 — Message Buffer na v2.0: mecanismo e dimensionamento mantidos

Data: 05/12/2026

Revê o ADR 0002 à luz da especificação v2.0 (secção 5, "Mecanismo de aquisição"). Não o substitui:
a decisão mantém-se e este ADR regista porquê.

## Contexto
A v2.0 obriga a manter o mecanismo sorteado (Message Buffer) e diz que os metadados novos do RF4'
não autorizam a sua substituição; se o dimensionamento deixar de ser adequado, tem de ser revisto e
justificado. A análise de impacto previa rever o ADR 0002 "se o item crescer".

O RF4' acrescenta a cada registo a hora UTC, um número de sequência monótono entre reinícios e o
indicador de sincronização. A pergunta é se a amostra que passa no buffer tem de crescer para os
levar.

## Decisão
O `sample_t` fica igual ao da tag `v1.0` (24 bytes) e a capacidade mantém-se em 8 mensagens,
8 × (4 + 24) = 224 bytes. Os metadados do RF4' não passam no buffer:

| Metadado | Onde é obtido |
|---|---|
| `seq` monótono | já era um campo do `sample_t`; passou a continuar entre reinícios porque a tarefa de aquisição reserva blocos de 64 números na NVS (`sensor.c`) |
| `uptime_ms` | já era o campo `timestamp_us` do `sample_t` |
| `ts` (UTC em ms) e `synced` | calculados pelo consumidor a partir de `timestamp_us` e do relógio acertado pelo SNTP (`sample_epoch_ms()`) |
| `boot` (contador de arranques) | lido da NVS uma vez no arranque, pela tarefa de telemetria |

O que cresceu foi o registo na fila persistente do cartão (ADR 0016), que é escrito pelos
consumidores, não pela tarefa de aquisição.

## Alternativas consideradas
- **Pôr `ts`, `boot` e `synced` no `sample_t`** (cerca de 40 bytes por amostra, 352 bytes no
  buffer): a tarefa de aquisição passaria a depender do estado do SNTP e da NVS, e a mesma
  informação já se obtém do `timestamp_us`. Sem ganho.
- **Aumentar a capacidade** para absorver falhas de rede: continua a não ser papel do buffer
  (ADR 0002). Na v2.0 quem absorve as falhas é a fila persistente no cartão (RF17).

## Consequências
- O registo de arranque continua a indicar a dimensão do buffer e o tamanho do `sample_t`; o
  `git diff v1.0 -- components/databus` não mostra alterações.
- Com o período de 60 s do RNF8, a margem de 8 mensagens passa de ~8 s para ~8 min.
- Se a estratégia do RNF8 incluir deep-sleep, o conteúdo do buffer (RAM) perde-se em cada ciclo:
  o nó só pode adormecer com o buffer vazio e as amostras já entregues aos consumidores. A
  verificar no ADR do RNF8.
