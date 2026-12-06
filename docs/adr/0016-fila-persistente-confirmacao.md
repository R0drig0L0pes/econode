# ADR 0016 — Fila persistente no cartão com confirmação de entrega

Data: 28/11/2026

Substitui o ADR 0008. Revê o ADR 0015 (reenvio sem espera periódica).

## Contexto
A especificação v2.0 exige que nenhuma leitura se perca por falta de rede e que as leituras sejam
entregues pela ordem de aquisição (RF17); que uma leitura só conte como entregue depois da
confirmação do transporte, PUBACK em MQTT com QoS 1 (RF5'); que o cartão seja uma fila persistente
cujo estado de entrega sobreviva a um reinício, com hora UTC e um número de sequência monótono
(RF4'); e que a tarefa de telemetria seja avisada dos pendentes por task notification, sem consultar
a fila periodicamente (secção 5).

O backlog da v1.0 (ADR 0008) não cumpre isto: só guardava as mensagens que falhavam; uma mensagem
contava como enviada quando `esp_mqtt_client_publish()` a aceitava, e perdia-se se a placa
reiniciasse antes do PUBACK; acima de 256 kB as mensagens eram descartadas; o reenvio acordava a
tarefa a cada 100 ms; e o `seq` recomeçava a cada arranque.

## Decisão
- **Gravar antes de enviar.** Cada leitura é acrescentada a `/sdcard/backlog.txt` (uma linha JSON)
  antes de qualquer tentativa de envio. O nome do ficheiro mantém-se, para que um backlog da v1.0
  também seja entregue.
- **Estado de entrega.** `/sdcard/backlog.idx` guarda a posição, em bytes, da primeira leitura por
  confirmar. É gravado de forma atómica (`storage_write_file_atomic`) a cada 10 confirmações. Quando
  tudo está confirmado e o ficheiro passa de 32 kB, os dois ficheiros recomeçam vazios.
- **Confirmação.** As leituras são publicadas por ordem, com QoS 1, com no máximo 8 à espera do PUBACK
  (janela). O PUBACK (`MQTT_EVENT_PUBLISHED`, pelo `msg_id`) marca a leitura; a posição confirmada só
  avança pela ordem da janela. Ao perder a ligação, ou ao mudar de transporte, a janela é esvaziada e
  o envio recomeça na primeira leitura por confirmar.
- **Sinalização.** A tarefa espera só em `xTaskNotifyWait()` sem timeout e é acordada por bits:
  amostra nova, PUBACK, ligação, desligação e mudanças de configuração. Os bits só sinalizam; os
  dados ficam na fila do cartão e na fila de amostras do databus.
- **seq monótono.** O sensor reserva na NVS blocos de 64 números; a NVS é escrita uma vez por bloco.
  Depois de um reinício, o `seq` continua no bloco seguinte.
- **Hora (RF4').** Cada leitura leva `ts` (UTC em ms, do SNTP), `boot` (contador de arranques na NVS)
  e `uptime_ms`. Antes da primeira sincronização, `ts` é 0 e `synced` é 0. Se o relógio for acertado
  no mesmo arranque, o `ts` é reconstruído no envio a partir do `uptime_ms` e a leitura sai com
  `synced` 2. Leituras de arranques anteriores sem sincronização ficam com `ts` 0: o `boot`, o
  `uptime_ms` e o `seq` continuam a ordená-las.
- **Sem cartão.** As leituras ficam numa fila de 32 entradas em RAM, enviada só quando não houver
  leituras mais antigas por enviar no ficheiro; quando o cartão volta, passam para o ficheiro. Se a
  fila encher, perde-se a mais antiga ainda não enviada e a perda é contada no campo `lost` do JSON.
- **Pendentes (RF18).** O número de leituras por confirmar vai no campo `pending` do JSON e no `f:N`
  do ecrã.

## Alternativas consideradas
- **Índice gravado a cada confirmação:** sem duplicados depois de um reinício, mas uma escrita
  atómica no cartão a cada 2 s, só para o índice.
- **Estado por registo dentro do ficheiro** (marcar cada linha como confirmada): reescrever linhas a
  meio do ficheiro em FAT é caro e arriscado numa falha de energia.
- **Confiar na outbox do esp-mqtt:** fica em RAM e perde-se num reinício.
- **Uma leitura de cada vez (janela 1):** ordem trivial, mas uma ida e volta ao broker por leitura
  torna o reenvio de um backlog grande muito lento.

## Consequências
- Entrega "pelo menos uma vez": depois de um reinício ou de uma falha de ligação, podem repetir-se
  até 10 leituras já entregues (as confirmadas desde a última gravação do índice) e as da janela.
  O `seq`, monótono, permite ao servidor eliminá-las.
- O `seq` salta até 63 números num reinício; não há leituras nesses números.
- Uma escrita no cartão por leitura, e mais uma a cada 10 confirmações.
- Limitação: se o nó arrancar sem cartão, uma fila antiga que ainda esteja no cartão só é enviada
  depois das leituras em RAM, fora de ordem.
- Validado a 26/11 (docs/evidences/rf17-rf5-rf4-fila.log): sem rede durante ~60 s e com um reinício a
  meio, todas as leituras foram entregues por ordem.
