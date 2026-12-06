# ADR 0018 — Transporte CoAP: POST confirmável e recurso observável

Data: 28/11/2026

Complementa os ADR 0016 e 0017.

## Contexto
O RF12 acrescenta a telemetria sobre CoAP (`coap://`; `coaps://` com o RF15) e o RF14 exige mensagens
confirmáveis com token, retransmissão e deteção de duplicados, e um recurso observável (RFC 7641). A
fila persistente (ADR 0016) só avança uma leitura quando o transporte a confirma (RF5'), e o
transporte é escolhido pelo URI atrás da interface do ADR 0017. Ao contrário do MQTT, o CoAP corre
sobre UDP: não há ligação nem broker, e a confirmação é o ACK de cada mensagem.

## Decisão
- **Biblioteca:** libcoap 4.3 (componente `espressif/coap`), compilada com suporte de cliente e de
  servidor e em modo thread-safe. Uma tarefa própria corre `coap_io_process()`; a tarefa da telemetria
  chama `publish()` em paralelo.
- **Envio (cliente):** cada leitura é um POST confirmável (CON) com Content-Format
  `application/json`, para o caminho do URI ou, se o URI não tiver caminho, para `<base>telemetry`.
  O token (4 bytes) leva o identificador de envio que `publish()` devolve, e a resposta 2.xx com esse
  token é a confirmação de entrega (`on_delivered`). A janela de 8 leituras em trânsito do ADR 0016
  mantém-se.
- **Retransmissão:** a da pilha CoAP, com os valores por omissão do RFC 7252 (ACK_TIMEOUT 2 s,
  ACK_RANDOM_FACTOR 1,5, MAX_RETRANSMIT 4, recuo exponencial). Esgotadas as retransmissões (ou com um
  erro ICMP), o servidor é dado como inalcançável: o transporte gera o evento de desligado, a fila
  rebobina para a primeira leitura por confirmar e o envio é retomado 10 s depois. Como o UDP não
  tem ligação, "ligado" significa apenas que se volta a enviar e se esperam os ACK.
- **Respostas de erro:** uma resposta 4.xx ou 5.xx é tratada como servidor indisponível, não como
  entrega: a leitura fica na fila.
- **Duplicados:** os identificadores dos últimos 16 envios confirmados ficam registados; uma segunda
  confirmação do mesmo token é ignorada, para não avançar a fila duas vezes. No lado do servidor, a
  pilha CoAP responde a pedidos CON repetidos (mesmo message id) sem executar o handler de novo.
- **Recurso observável (servidor):** a placa expõe `<base>telemetry` (`/econode/1031/telemetry`) na
  porta UDP 5683. GET devolve a última leitura (2.05, JSON); com Observe, cada leitura nova é
  notificada aos observadores por mensagens confirmáveis. As notificações são geradas na aquisição
  (`offer()`, chamado para cada leitura nova, haja ou não servidor), e não no envio da fila, para que
  um observador nunca receba leituras antigas durante o reenvio de um backlog.

## Alternativas consideradas
- **Usar o seq da leitura como token:** dispensaria o identificador de envio, mas uma leitura
  reenviada depois de rebobinar teria o mesmo token que o envio anterior, e uma confirmação atrasada
  do envio antigo podia confundir-se com a do novo. O identificador de envio é sempre novo.
- **Mensagens não confirmáveis (NON):** menos tráfego, mas sem confirmação de entrega, contra o
  RF5'.
- **Retransmissão própria na telemetria:** duplicaria o que a pilha CoAP já faz segundo o RFC 7252.
- **Notificar os observadores no envio da fila:** um observador receberia o backlog inteiro em
  rajada, com leituras antigas como se fossem o estado atual do recurso.
- **Valores de retransmissão menores:** detetariam mais cedo um servidor inalcançável, mas
  afastam-se do RFC e aumentam o tráfego em redes lentas; o atraso não perde leituras, que ficam na
  fila.

## Consequências
- Mudar entre MQTT e CoAP é só mudar o URI (ADR 0017); a fila não sabe qual dos dois está ativo.
- Com o servidor inalcançável, passam cerca de 60 a 93 s até o transporte o declarar (soma das
  retransmissões com o fator aleatório); as leituras continuam a ser gravadas e o campo `pending`
  sobe (RF18).
- O recurso observável só existe enquanto o transporte CoAP está ativo; ao mudar para MQTT os
  observadores perdem a subscrição.
- Em `coap://`, o recurso pode ser lido por qualquer dispositivo da mesma rede, sem autenticação; o
  `coaps://` com DTLS e PSK (RF15) resolve-o.
- Validado a 26/11: entrega com confirmação e sem duplicados (docs/evidences/rf12-rf5-coap.log),
  retransmissões esgotadas e backlog entregue por ordem depois (rf12-rf17-coap-falha.log) e 31
  notificações seguidas do recurso observável (rf14-observe.log).
