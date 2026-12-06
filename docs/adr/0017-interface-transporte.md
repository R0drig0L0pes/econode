# ADR 0017 — Interface de transporte escolhida pelo URI, com troca ordenada em execução

Data: 28/11/2026

Substitui o ADR 0007. Complementa o ADR 0016.

## Contexto
A especificação v2.0 acrescenta o CoAP (`coap://`, `coaps://`) aos esquemas MQTT (RF12) e exige que o
protocolo seja determinado só pelo URI do ficheiro de configuração, e que uma mudança do URI em
execução faça uma transição ordenada para o novo transporte, sem perder registos pendentes (RF13).
A confirmação de entrega passa a ser a do transporte: PUBACK em MQTT, ACK da mensagem CON em CoAP
(RF5').

O ADR 0007 assentava num único cliente esp-mqtt para todos os esquemas e afastava uma abstração
de transporte "enquanto um só cliente cobre todos os esquemas". Com o CoAP, essa condição deixa de se
verificar.

## Decisão
- **Interface privada da telemetria** (`components/telemetry/transport.h`): `start(uri, base de
  tópicos, id do cliente, eventos)`, `stop()` e `publish(payload)`, que devolve um identificador; e
  três eventos: ligado, desligado e entregue (com o identificador). A fila persistente (ADR 0016) só
  conhece esta interface.
- **Registo** (`transport.c`): o primeiro transporte cujo `handles(uri)` aceite o esquema é o usado.
  O MQTT (`transport_mqtt.c`, `mqtt://`, `mqtts://`, `ws://`, `wss://`) mantém as decisões do ADR
  0007: tópicos `<base>telemetry` e `<base>status`, QoS 1, `online` retido, Last Will `offline`,
  keep-alive de 30 s e `ca.pem` no cartão para TLS. O CoAP (`transport_coap.c`, `coap://`) entrou
  como uma implementação nova e uma entrada no registo, sem alterar a fila (ADR 0018).
- **Troca ordenada:** quando o URI muda, a fila deixa de publicar leituras novas e espera que as que
  estão em trânsito sejam confirmadas pelo transporte antigo, no máximo 5 s (ou até ele se desligar).
  Depois para-o, arranca o novo e retoma na primeira leitura por confirmar. A espera termina por
  notificação (confirmação, desligação ou temporizador), sem consultas periódicas.
- **Logs sem credenciais:** um URI pode trazer utilizador e palavra-passe; só o esquema é escrito
  nos logs (telemetria e configuração), RNF6'.

## Alternativas consideradas
- **Manter o cliente MQTT e acrescentar o CoAP com `if` por esquema na telemetria:** a fila e a
  confirmação ficariam misturadas com dois protocolos, e cada novo esquema mexeria no código da fila.
- **Trocar logo, sem esperar pelas confirmações:** mais simples, e sem perdas (as leituras por
  confirmar são reenviadas), mas com duplicados no servidor em cada troca.
- **Dois transportes ativos em paralelo durante a troca:** sem pausa nas publicações, mas a ordem de
  entrega deixaria de ser garantida entre os dois.

## Consequências
- O transporte muda só pelo URI, no `config.json` ou por BLE, sem recompilar nem reiniciar.
- Durante uma troca, as publicações param no máximo 5 s; as leituras continuam a ser gravadas na
  fila e nenhuma se perde.
- Se o transporte antigo não confirmar a tempo, as leituras sem confirmação são reenviadas pelo novo
  e podem repetir-se; o `seq` identifica-as.
- A configuração só aceita esquemas com transporte: os quatro do MQTT e `coap://`; `coaps://` entra
  com o RF15. Se um esquema aceite ficar sem transporte, as leituras ficam na fila, à espera.
- Validado a 26/11 (docs/evidences/rf13-rf5-transporte.log): de `mqtt://` para `ws://` e de volta,
  por BLE, com 150 leituras seguidas, sem falhas, duplicados nem trocas de ordem. Também de `mqtt://`
  para `coap://` e de volta, sem duplicados nem reenvio das leituras confirmadas por CoAP
  (rf12-rf5-coap.log).
