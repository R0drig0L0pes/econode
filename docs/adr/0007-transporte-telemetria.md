# ADR 0007 — Transporte da telemetria: um único cliente esp-mqtt, esquema escolhido pelo URI

Data: 15/11/2026

Substituído pelo ADR 0017 (especificação v2.0).

## Contexto
O enunciado exige suportar `mqtt://` e `ws://`, escolhidos apenas pelo URI do `config.json`.
O guião do lab 8 (Questão 8) mostra que `ws://` é MQTT sobre WebSocket: o mesmo cliente
`espressif/mqtt` liga-se ao broker pelo porto WebSocket (8080 no test.mosquitto.org) só por mudar o URI. A versão 1.0 do modelo de arquitetura tinha assumido um WebSocket "puro" com servidor próprio.

## Decisão
- Um único cliente `esp_mqtt_client` recebe o URI tal como está no ficheiro; o esquema seleciona TCP, TLS, WebSocket ou WebSocket+TLS (`mqtt://`, `mqtts://`, `ws://`, `wss://`).
- Tópicos `<base>telemetry` (JSON por amostra, QoS 1) e `<base>status` (`online`/`offline`, QoS 1, retido; `offline` é o Last Will). Keep-alive de 30 s.
- Em TLS, se existir `/sdcard/ca.pem` é esse o certificado de confiança (broker local do lab 8); caso contrário usa-se o bundle de CAs públicas do ESP-IDF.
- A dependência `esp_websocket_client` foi removida.

## Alternativas consideradas
- WebSocket puro com `esp_websocket_client`: exigia um servidor próprio, sem tópicos, QoS nem Last Will, e duplicava a lógica de reconexão.
- Abstração `telemetry_backend_t` com dois backends: desnecessária enquanto um só cliente cobre todos os esquemas; fica como ponto de extensão se o cliente pedir HTTP ou CoAP.

## Consequências
- Mudar de transporte é só editar o URI no `config.json` (ou escrevê-lo por BLE). O código é o mesmo para os quatro esquemas.
- Com `ws://` continua a ser MQTT: os tópicos, o QoS, as mensagens retidas e o Last Will funcionam da mesma forma. Muda apenas a forma como as mensagens viajam até ao broker.
- Sobrecarga por mensagem: em `mqtt://` cada publicação leva o cabeçalho MQTT (2 B) e o tópico (cerca de 22 B) além dos dados. Em `ws://` soma-se ainda o cabeçalho de trama WebSocket (6 a 8 B, porque o cliente tem de aplicar uma máscara aos dados).
- Estabelecimento da ligação: `mqtt://` abre a ligação TCP e envia o CONNECT. `ws://` faz primeiro um pedido HTTP de *Upgrade* e só depois o CONNECT, por isso o arranque troca mais bytes.
- Comportamento em falha: igual nos dois, porque é o mesmo cliente. O keep-alive de 30 s deteta a perda, o broker publica o Last Will `offline` e o esp-mqtt volta a ligar a cada 5 s; entretanto as mensagens vão para o backlog (ADR 0008).
- Custo energético: semelhante, porque ambos mantêm uma ligação TCP aberta e só transmitem por amostra e por keep-alive. O `ws://` gasta um pouco mais, pelos bytes extra em cada mensagem e no arranque.
- Quando usar cada um: `mqtt://` por omissão, por ser o mais leve. `ws://` só em redes que bloqueiam o porto 1883 e só deixam passar tráfego web (proxies, firewalls).
