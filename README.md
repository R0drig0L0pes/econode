# EcoNode-1031

Nó autónomo de monitorização ambiental, projeto final de Dispositivos Conectados 2026/2027.
Usa uma ESP32-C6-DevKitC-1 com sensor DHT20, ecrã TFT de 0,96" com leitor microSD, LED RGB,
potenciómetro, Wi-Fi (MQTT e CoAP) e Bluetooth LE.

## Grupo

P3-G10: Rodrigo Lopes (113811) e Afonso Vieira (112822).

- node_id: 1031 (S = 31, D = 1)
- Tópicos MQTT: econode/1031/
- UUID do serviço GATT de configuração: E0C0DE00-0000-4000-8000-000000000407
- Mecanismo da tarefa de aquisição: Message Buffer

## Compilar e gravar

Requer o ESP-IDF v6.1.0. As dependências externas estão declaradas nos ficheiros idf_component.yml
e as versões ficam fixadas em dependencies.lock.

    idf.py set-target esp32c6
    idf.py build flash monitor

Usar a porta UART da placa, porque a porta USB nativa desliga-se durante o light-sleep.

Copiar sdcard/config.json para a raiz do cartão (FAT32) e preencher o SSID e a palavra-passe. Se o
ficheiro não existir ou não tiver credenciais Wi-Fi, o nó arranca com os valores por omissão e entra
em provisionamento por BLE; a configuração recebida é gravada no cartão. Para usar mqtts:// ou wss://
com um broker de certificado próprio, colocar também o ca.pem na raiz do cartão (a CA do broker
local do ADR 0019 já vem compilada no firmware).

## Ligações

Valores por omissão, alteráveis no menuconfig (EcoNode board wiring):

- SPI: SCK 21, MOSI 19, MISO 20
- microSD: CS 18
- TFT: CS 22, DC 23, RST 3, retroiluminação 2
- Alimentação do módulo do ecrã e do cartão: Vin a 5 V (com 3,3 V o cartão falha nos picos de corrente)
- DHT20: SDA 6, SCL 7
- Potenciómetro: GPIO 1 (ADC1)
- LED RGB: GPIO 8 (na placa)

O ecrã está configurado para a revisão B do módulo. Para a revisão A, ajustar os offsets, a
inversão e a ordem de cores em EcoNode display, no menuconfig.

## Utilização

- LED: verde a funcionar, amarelo breve em cada envio, azul em provisionamento, vermelho com falha do
  sensor, do cartão ou da rede.
- Potenciómetro: brilho do ecrã; no fim da escala a retroiluminação desliga-se.
- Servidor de telemetria escolhido pelo esquema do URI: mqtt://, mqtts://, ws://, wss://, coap:// ou
  coaps:// (PSK nos campos telemetry.psk_identity e telemetry.psk). Uma alteração de rede (Wi-Fi, URI
  ou PSK) fica 60 s em teste e é revertida se o servidor não for alcançado.
- MQTT, em econode/1031/: telemetry (um JSON por leitura, com seq, ts em ms UTC, temp_c, hum_pct,
  pending, lost e battery), status (online, ou offline pelo Last Will; retido), config (eco da
  configuração, sem segredos; retido) e config/set (alterações de period_s e uri).
- CoAP: cada leitura num POST confirmável para o caminho do URI; a placa serve
  /econode/1031/telemetry (observável) e /econode/1031/config (observável; PUT só por coaps://).
- BLE, nome EcoNode-1031. Sem emparelhar: Environmental Sensing (0x181A: temperatura 0x2A6E e
  humidade 0x2A6F, read e notify) e Battery Service (0x180F: 0x2A19, read e notify). Serviço de
  configuração E0C0DE00-0000-4000-8000-000000000407, com emparelhamento LE Secure Connections e o
  código de 6 dígitos mostrado no ecrã; cada valor começa pelo byte de versão 01:

| Característica | Acesso | Valor depois de 01 |
|---|---|---|
| E0C0DE01 período | read, write | uint16 LE em segundos, de 1 a 3600 |
| E0C0DE02 SSID | write | UTF-8, 1 a 32 bytes |
| E0C0DE03 palavra-passe | write | UTF-8, 0 a 64 bytes |
| E0C0DE04 URI | read, write | UTF-8; na leitura, utilizador e palavra-passe como *** |
| E0C0DE05 comando | write | 01 aplicar o Wi-Fi e gravar, 02 reiniciar |
| E0C0DE06 estado | read, notify | rede, provisionamento, cartão, sensor, relógio, pendentes (uint16 LE) |
| E0C0DE07 PSK do coaps:// | write | comprimento da identidade (1 byte), identidade, chave (1 a 64 bytes) |
| 0x2A19 nível da bateria | write | 0 a 100 simulado, FE descarga simulada, FF alimentação real |

  Valores com mais de 20 bytes (URI, PSK) exigem pedir um MTU maior no telemóvel antes de escrever.
- Painel de demonstração em tempo real: tools/painel/LEIAME-painel.md.

## Estrutura

Plataforma
- board: barramentos I2C e SPI, mapa de pinos, mutex do SPI
- storage: montagem e acesso aos ficheiros do cartão
- power: frequência dinâmica e light-sleep automático

Núcleo
- config: leitura, validação e gravação do config.json
- status: estado global do sistema e LED RGB
- oplog: log de operações (ops.log)
- databus: Message Buffer e distribuição das amostras pelos consumidores

Produtores
- sensor: leitura do DHT20
- backlight: potenciómetro e brilho do ecrã

Consumidores
- datalog: registo das leituras (readings.csv)
- display: ecrã ST7735
- telemetry: Wi-Fi, SNTP, fila persistente de leituras e transportes (MQTT e CoAP, escolhidos pelo URI)
- ble: serviço ESS, serviço de configuração e emparelhamento

Outras pastas
- main: ordem de arranque
- arquitetura.pdf: modelo de arquitetura
- docs/adr: registos de decisão de arquitetura (0001 a 0022)
- docs/analise-impacto.md: análise de impacto da especificação v2.0
- docs/energia.md: estratégia de consumo, interfaces de gestão de energia usadas e medições com o PPK2
- docs/evidences: evidências dos testes
- docs/relatorio: relatório final (LaTeX e PDF)
- tools/energia: análise das gravações do PPK2 e programa de teste do deep-sleep e da janela de rádio (RNF8)
- tools/painel: painel Node-RED para ver as leituras em tempo real na demonstração
- sdcard: config.json de exemplo

## Estado dos requisitos

Testes no hardware a 15/11, 21/11, 26/11, 03/12, 04/12, 05/12 e 06/12; as evidências estão em docs/evidences/.

| Req. | Descrição abreviada | Estado | Evidência de validação |
|---|---|---|---|
| RF1 | Aquisição periódica DHT20 | validado | rf1-periodo-mqtt.log |
| RF2 | Visualização no TFT | validado | rf18-ecra-pendentes.mp4 |
| RF3 | Indicação de estado no LED RGB | validado | rf3-led-estado.mp4, rf3-led-estado.log (azul: registo da consola; demonstrado na defesa) |
| RF4 | Registo de leituras e log no microSD | validado | rf4-cartao.txt (cruzado com rf18-ecra-pendentes.log e rf3-led-estado.log) |
| RF5 | Publicação para servidor de telemetria | validado | rf5-rnf2-mqtt.log, rf5-last-will.log, rf13-rf5-transporte.log |
| RF6 | Brilho do ecrã por potenciómetro | validado | rf6-potenciometro.mp4 |
| RF7 | Configuração a partir de JSON | validado | arranque-consola.log |
| RF8 | GATT Environmental Sensing Service | validado | rf8-ble.txt |
| RF9 | Serviço GATT proprietário de configuração | validado | rf8-ble.txt, rf9-rf10-consola.log |
| RF10 | Provisionamento em campo por BLE | validado | rf9-rf10-consola.log, rf1-rf10-mqtt.log |
| RF11 | Estratégia de redução de consumo | validado | rf11-v1.0-placa-5v.md (estratégia em docs/energia.md e ADR 0011) |
| RNF1 | Distribuição por tarefas, sem bloqueio mútuo | validado | rf4-rnf1-consola.log, rf18-ecra-pendentes.log, rnf7-dependencias.md |
| RNF2 | Tolerância a falhas de rede | validado | rf5-rnf2-mqtt.log |
| RNF3 | Tempo de resposta adequado | validado | rnf3-tempos-resposta.md |
| RNF4 | Interface simples e intuitiva | validado | rnf4-interface.md (teste com um utilizador), rnf4-ecra-arranque.jpg, rnf4-ecra-provisionamento.jpg |
| RNF5 | Parâmetros alteráveis sem recompilação | validado | rf7-config-mqtt.log, rf13-rf5-transporte.log |
| RNF6 | Práticas de segurança | validado | rf8-ble.txt, rf9-rf10-consola.log, rnf6-uri-mascarado.txt, rf4-cartao.txt (ops.log sem credenciais) |
| RNF7 | Interfaces públicas e independência entre módulos | validado | rnf7-dependencias.md |

Requisitos da especificação v2.0 (a tabela acima regista o estado da v1.0, tag v1.0; os
requisitos alterados substituem os correspondentes da v1.0):

| Req. | Descrição abreviada | Estado | Evidência de validação |
|---|---|---|---|
| RF12 | Telemetria sobre CoAP (coap://, coaps://) | validado | rf12-rf5-coap.log, rf12-rf17-coap-falha.log, rf12-rf14-coap-ping.log, rf15-coaps-psk.log |
| RF13 | Transporte escolhido pelo URI, mudança em execução sem perdas | validado | rf13-rf5-transporte.log |
| RF14 | CoAP confirmável e recurso observável (RFC 7641) | validado | rf12-rf5-coap.log, rf12-rf17-coap-falha.log, rf14-observe.log, rf12-rf14-coap-ping.log |
| RF15 | coaps:// com DTLS e PSK | validado | rf15-coaps-psk.log |
| RF16 | Comparação medida entre transportes | validado | rf16-transportes.md, rf16/ |
| RF17 | Nenhuma leitura perdida, entrega por ordem | validado | rf17-rf5-rf4-fila.log |
| RF18 | Leituras pendentes no TFT e na telemetria | validado | rf18-ecra-pendentes.mp4, rf18-ecra-pendentes.log, rf12-rf17-coap-falha.log |
| RF19 | Battery Service BLE e nível na telemetria | validado | rf19-rf9-ble.txt, rf19-bateria-mqtt.log |
| RF4' | Registos com hora UTC e seq; cartão como fila persistente | validado | rf17-rf5-rf4-fila.log |
| RF5' | Entrega só após confirmação (PUBACK, ACK CoAP) | validado | rf17-rf5-rf4-fila.log, rf13-rf5-transporte.log, rf12-rf5-coap.log |
| RF7' | Configuração em execução por GATT e telemetria, com reversão | validado | rf7-config-mqtt.log, rf7-mosquitto-local.log, rf7-corte-energia.log, rf12-rf14-coap-ping.log |
| RF9' | LE Secure Connections com passkey; bonds persistentes | validado | rf19-rf9-ble.txt, rf9-bond-consola.log |
| RNF6' | PSK e credenciais ilegíveis após escrita | validado | rnf6-uri-mascarado.txt, rf15-coaps-psk.log |
| RNF8 | Corrente média ≤ 30 % da v1.0 (período ≥ 60 s) | em curso | limite 6,03 mA (rf11-v1.0-placa-5v.md); programa de teste: deep-sleep 3,5 mA (rnf8-patamar-deep-sleep.md, rnf8-degrau-led.md), janela de rádio 4,97 mA (rnf8-janela-radio.md); falta o firmware v2 |

**RNF8 (em curso, estado final).** O limite é 0,30 × 20,10 mA = 6,03 mA, com a referência da v1.0
medida na entrada de 5 V com período de 60 s (rf11-v1.0-placa-5v.md). O firmware v2 não usa
deep-sleep: fica sempre ligado à rede em light-sleep e consumiu 34 a 43 mA nas gravações do RF16,
com o mesmo período de 60 s (rf16-transportes.md). Com o programa de teste tools/energia/teste_deep_sleep ficou demonstrado
que o limite é alcançável: deep-sleep a 3,5 mA, depois de corrigido o bit a mais que o LED lia ao
acordar (rnf8-degrau-led.md), e uma janela de rádio por minuto (Wi-Fi, uma mensagem MQTT QoS 1 e
deep-sleep) com 4,97 mA de média, religando ao ponto de acesso e ao canal guardados
(rnf8-janela-radio.md). Não foi validado porque estas técnicas não chegaram ao firmware v2: falta
juntar à janela a leitura do sensor e a escrita no cartão, medir 300 s no cenário da referência e
registar num ADR que o BLE não anuncia durante o deep-sleep, ao contrário da referência.

## Registo de progresso

<!--
Uma entrada por semana, até sexta-feira, num commit "log: semana N" com a tag semana-N.
As entradas anteriores não se alteram.
-->

### Semana 3 (09/11 a 15/11)

**Requisitos trabalhados:** RF1 a RF11, RNF1 a RNF7

**Trabalho realizado.** Inclui o trabalho das semanas anteriores, que ficaram sem entrada.
- Semana 1 (26/10 a 01/11): planeamento, estrutura dos componentes e ADR 0001 a 0005; modelo de
  arquitetura v1.0.
- Semana 2 (02/11 a 08/11): montagem das ligações na breadboard (DHT20, ecrã, cartão,
  potenciómetro) e teste do DHT20.
- Semana 3 (09/11 a 15/11): implementação de todos os módulos: aquisição do DHT20 com Message
  Buffer e dispatcher (components/sensor, components/databus), configuração (components/config),
  cartão e registos (components/storage, components/datalog, components/oplog), ecrã e
  retroiluminação (components/display, components/backlight), estado e LED (components/status),
  Wi-Fi, MQTT e backlog (components/telemetry), BLE (components/ble) e energia (components/power).
  ADR 0006 a 0015, modelo de arquitetura v1.1 e painel MQTT para a demonstração.
  Primeiros testes no hardware (15/11): montagem completa do módulo do ecrã e do cartão e
  correções no firmware a partir dos testes (components/storage, components/display,
  components/datalog, components/board, components/ble, components/sensor).

**Decisões tomadas.** ADR 0001 a 0022 em docs/adr/, em particular: dimensionamento do Message
Buffer (0002), dispatcher com uma fila por consumidor (0003), um único cliente MQTT para mqtt:// e
ws:// (0007), backlog no cartão (0008), segurança BLE com Passkey Entry (0009), light-sleep
automático sem deep-sleep (0011) e tarefas acordadas só por eventos (0015). Decisões tiradas dos
testes no hardware: período de amostragem marcado por um esp_timer e RST do ecrã mantido durante o
sono (0011), ordem de cores BGR do painel (0013) e cartão a 10 MHz (0014).

**Estado dos requisitos no fim da semana.** Validados: RF5 e RF8. Funcionais: RF2, RF7, RF9, RF10,
RNF2 e RNF6. Em curso: RF1, RF3, RF4, RF6, RF11, RNF1, RNF3, RNF4, RNF5 e RNF7 (tabela acima).

**Dificuldades.**
- Nome config_save em conflito com a pilha Bluetooth: resolvido (passou a config_persist).
- O light-sleep com BLE exige CONFIG_ESP_PHY_MAC_BB_PD: resolvido em sdkconfig.defaults.
- Com o tick a 100 Hz, pdMS_TO_TICKS(5) dá 0 ticks nos atrasos do DHT20 e do ecrã: resolvido com
  arredondamento para cima.
- Caminhos demasiado longos no Windows ao compilar fora da pasta do projeto: contornado.
- Cálculo de D no enunciado diferente do usado no lab 8: pendente (enunciado a rever; usado
  node_id 1031).
- Cartão a 20 MHz: as escritas de vários setores falhavam com as ligações em breadboard. Resolvido
  (10 MHz, opção no menuconfig; ADR 0014).
- Escritas no cartão falham quando o rádio Wi-Fi arranca: contornado (a gravação do config.json é
  repetida); algumas linhas do backlog perdem-se nesse instante. Pendente: melhorar a alimentação.
- Ecrã preso no ecrã de arranque: o RST do TFT ficava a flutuar no light-sleep. Resolvido.
- Cores trocadas (azul aparecia vermelho): o painel usa ordem BGR. Resolvido no menuconfig.
- Opção "0 = gravar cada amostra" do datalog não compilava. Resolvido.
- Período de amostragem de 2,27 s em vez de 2 s: os ticks atrasam-se ~13 % com o light-sleep.
  Corrigido com um esp_timer; por validar no hardware.
- Mau contacto num fio do SPI ao mudar a alimentação do módulo: resolvido.

**Verificações efetuadas.** Compilação com o ESP-IDF 6.1 sem erros nem avisos (45 % da partição
livre). Na placa, consola pela UART: DHT20 a responder (21,9 °C, 72,5 %); BLE testado do PC sem
emparelhar (anúncios, tabela GATT, ESS, notificações a cada ~2 s; rf8-ble.txt); provisionamento
completo pelo nRF Connect com Passkey Entry (rf9-rf10-consola.log); telemetria MQTT no
test.mosquitto.org com status "online" retido e reenvio do backlog por ordem, 582 mensagens de 4
arranques sem duplicados (rf5-rnf2-mqtt.log). Por testar: potenciómetro e LITE (não ligados),
transporte ws://, Last Will, medições de energia.

**Divisão de trabalho.** Trabalho repartido em partes iguais.

**Utilização de ferramentas de geração assistida.** Assistente de IA generativa utilizada parcialmente no código, nos
ADR, na documentação e no apoio aos testes no hardware.

**Trabalho previsto para a semana seguinte.** Validar o período de amostragem com o esp_timer
(RF1), ligar o LITE e o potenciómetro (RF6), testar o LED, o ws:// e o Last Will (RF3, RF5) e as
escritas no cartão com o Wi-Fi ativo (RF4). Medições de consumo com o PPK2 (RF11)
e preparação da demonstração, com evidências em docs/evidences/.

### Semana 4 (16/11 a 22/11)

**Requisitos trabalhados:** RF1, RF4, RF5, RF6, RF10, RNF1, RNF2

**Trabalho realizado.**
- Revisão da tabela de requisitos face às evidências existentes (RF7, RF9 e RNF2 passaram a
  validados; RNF5 e RNF7 a funcionais).
- Testes no hardware (21/11): firmware com o período marcado por um esp_timer gravado na placa;
  ligação do potenciómetro (GPIO 1) e do LITE (GPIO 2); provisionamento completo por BLE sem
  cartão; diagnóstico das falhas do cartão.
- Correção na telemetria (components/telemetry): sem cartão, as mensagens novas eram retidas atrás
  de um backlog que não se conseguia ler nem escrever, e perdiam-se. Passam a ser enviadas
  diretamente; o backlog antigo é reenviado quando o cartão voltar.

**Decisões tomadas.** Manter o cartão a 10 MHz: a 4 MHz houve menos erros de CRC, mas a
inicialização do Wi-Fi bloqueou. Sem cartão, a telemetria tem prioridade sobre a ordem das
mensagens (o seq e o ts permitem reordenar no servidor).

**Estado dos requisitos no fim da semana.** Validados: RF1, RF5, RF6, RF7, RF8, RF9, RF10 e RNF2.
Funcionais: RF2, RNF5, RNF6 e RNF7. Em curso: RF3, RF4, RF11, RNF1, RNF3 e RNF4 (tabela acima).

**Dificuldades.**
- Cartão só funciona antes de o rádio arrancar: com o Wi-Fi e o BLE ativos falha na inicialização
  (send_op_cond) ou com erros de CRC. Troca do fio MISO, fios de alimentação mais curtos e
  reinserção do cartão sem efeito. Pendente: provável alimentação; testar um condensador entre
  3V3 e GND junto ao módulo ou outro cartão.
- Com o cartão a funcionar no arranque do rádio, a tarefa do Wi-Fi fica presa na inicialização e
  o BLE deixa de responder (watchdog). Não acontece sem cartão nem depende do light-sleep. Pendente
  (afeta RNF1).
- Telemetria parada quando o cartão falha depois do arranque: resolvido (ver acima).
- RST do ecrã ligado ao GPIO 2 (pino do LITE) em vez do GPIO 3: resolvido na montagem.
- GND do DHT20 mal ligado depois de mexer na breadboard: resolvido.
- Emparelhamento BLE perdido na placa ("peer removed pairing information"): resolvido apagando o
  emparelhamento no telemóvel e emparelhando de novo.
- Não foi possível fazer as medições de consumo com o PPK2 esta semana (RF11): passam para a
  semana seguinte.

**Verificações efetuadas.** Período de amostragem de 2,000 s: ts das mensagens MQTT a avançar
2000 ms (rf1-rf10-mqtt.log). Provisionamento por BLE (SSID, palavra-passe e URI) até ao status
"online" e à telemetria (rf1-rf10-mqtt.log). Last Will: status "offline" retido depois de
reiniciar a placa (rf5-last-will.log). Brilho do ecrã pelo potenciómetro e retroiluminação
apagada no fim da escala (rf6-potenciometro.mp4). Telemetria sem cartão: mensagens seguidas, sem
falhas nem duplicados. Compilação sem erros nem avisos.

**Divisão de trabalho.** Trabalho repartido em partes iguais.

**Utilização de ferramentas de geração assistida.** Assistente de IA generativa utilizada na
correção da telemetria, na documentação e no apoio aos testes no hardware.

**Trabalho previsto para a semana seguinte.** Isolar a falha do cartão com o rádio ativo e o bloqueio da inicialização do Wi-Fi (RF4, RNF1). Testar as cores
do LED (RF3) e o transporte ws:// (RF5). Medição de consumo com o PPK2 da v1.0, sobre a tag v1.0
(RF11; referência do RNF8), e tempos de resposta (RNF3).

### Semana 5 (23/11 a 29/11)

**Requisitos trabalhados:** RF1, RF4, RF5, RNF1, RNF6; v2.0: RF4', RF5', RF7', RF12, RF13, RF14, RF17,
RF18, RF9', RF19

**Trabalho realizado.**
- Depois da entrada da semana 4 (21/11): tag v1.0 e análise de impacto da especificação v2.0
  (docs/analise-impacto.md), com a tabela dos requisitos da v2.0 no README.
- Testes no hardware (26/11): diagnóstico da falha do cartão e do bloqueio da inicialização do
  Wi-Fi, com versões de teste do firmware (rádios desligados ou atrasados, ecrã desligado, sem o
  impulso de reset do ecrã, pull-ups no SPI e verificação de curto-circuitos entre pinos).
- Correção da ordem de arranque (main): o BLE passa a ser iniciado antes da telemetria.
- Nova evidência do RF1 com o light-sleep ativo (rf1-periodo-mqtt.log): a de 21/11 tinha sido
  capturada com uma versão de teste sem light-sleep.
- Início do âmbito mínimo da v2.0 (components/telemetry, components/sensor): fila persistente no
  cartão com confirmação por PUBACK, índice de entrega que sobrevive a reinícios, seq monótono entre
  arranques, contador de arranques, reconstrução da hora das leituras anteriores ao SNTP, fila em
  RAM sem cartão e campos pending e lost no JSON (formato 2). ADR 0016, que substitui o ADR 0008.
- RF9' (components/ble, sdkconfig.defaults): só LE Secure Connections, emparelhamento legacy recusado.
  Corrigido o estado BLE:SEG no ecrã num reencontro com emparelhamento guardado.
- RF19 (components/power, components/status, components/ble, components/telemetry): Battery Service
  (0x180F) com 100 % (alimentação USB, conforme o esclarecimento do docente) e simulação escrita no
  Battery Level: valor fixo, descarga simulada ou alimentação real; nível no campo battery do JSON.
- RNF6: o driver Wi-Fi escrevia o SSID na consola; as mensagens informativas do Wi-Fi foram
  desligadas.
- RF13 (components/telemetry): interface de transporte (transport.h) com a implementação MQTT
  (transport_mqtt.c) escolhida pelo esquema do URI; a fila só vê a interface e a confirmação de
  entrega passa a ser do transporte. Mudança do URI em execução com transição ordenada: param as
  publicações novas, esperam-se até 5 s as confirmações em trânsito e o novo transporte continua na
  primeira leitura por confirmar. O URI deixou de aparecer nos logs (pode ter credenciais).
- RF12 e RF14 (components/telemetry): transporte CoAP (transport_coap.c, libcoap) para coap://. Cada
  leitura vai num POST confirmável (CON) com um identificador de envio no token; a resposta 2.xx
  confirma a entrega (RF5'), respostas repetidas com o mesmo token são ignoradas e, esgotadas as
  retransmissões, o servidor é dado como inalcançável e o envio é retomado 10 s depois. A placa
  expõe o recurso observável /econode/1031/telemetry (RFC 7641), com uma notificação confirmável por
  cada leitura nova (ADR 0018).
- RF7' (components/config, components/storage, components/telemetry), implementado e ainda não
  testado no hardware: alterações pelo canal de telemetria (tópico econode/1031/config/set em MQTT)
  com validação de todos os campos antes de aplicar; recuperação no arranque de uma gravação do
  config.json interrompida por falha de energia; período de teste de 60 s para as alterações de rede
  (credenciais Wi-Fi ou URI), com reversão automática se o servidor não for alcançado; eco da
  configuração, sem segredos, no tópico econode/1031/config (retido) e no recurso CoAP
  /econode/1031/config (observável).
- CoAP (transport_coap.c), também por testar no hardware: o servidor passa a ser dado como
  alcançado só quando responde a um ping CoAP (antes era assumido ao arrancar), para que a
  confirmação das alterações de rede do RF7' também funcione em CoAP.

**Decisões tomadas.** Vin do módulo do ecrã e do cartão alimentado a 5 V (o módulo tem regulador
próprio; a 3,3 V o cartão ficava sem margem). BLE iniciado antes da telemetria, para que a
inicialização do rádio BLE não coincida com o arranque do Wi-Fi. Fila persistente com janela de 8
leituras à espera do PUBACK, índice gravado a cada 10 confirmações (aceitam-se duplicados, que o
seq identifica) e tarefa acordada só por notificações (ADR 0016). Transporte atrás de uma interface,
para o CoAP entrar só com uma implementação nova; na troca, esperar as confirmações antes de parar o
transporte antigo, para evitar duplicados (ADR 0017, que substitui o ADR 0007). No CoAP, o token
leva o identificador de envio que a fila espera na confirmação; as retransmissões usam os valores
por omissão do RFC 7252 (ACK_TIMEOUT 2 s, MAX_RETRANSMIT 4). As notificações do recurso observável
são geradas na aquisição e não no reenvio da fila, para um observador nunca receber leituras
antigas (ADR 0018). No RF7', as alterações de rede só são gravadas no cartão depois de confirmadas
pelo servidor, para que um reinício durante o período de teste volte à configuração que funcionava.
Pelo canal de telemetria só se aceitam o período e o URI; as credenciais Wi-Fi ficam só no GATT,
com ligação cifrada e autenticada (RF9'), e em CoAP as alterações são recusadas até haver coaps://
(RF15). Para o canal de configuração, passa a usar-se um broker Mosquitto local com TLS,
autenticação e permissões por tópico, em vez do broker público (por instalar).

**Estado dos requisitos no fim da semana.** Validados: RF1, RF5, RF6, RF7, RF8, RF9, RF10 e RNF2.
Funcionais: RF2, RF4, RNF5, RNF6 e RNF7. Em curso: RF3, RF11, RNF1, RNF3 e RNF4. v2.0: validados
RF4', RF5', RF13, RF14, RF17, RF9' e RF19; em curso RF7' (por testar no hardware), RF12 (falta o
coaps://, com o RF15) e RF18 (falta a evidência no ecrã); os restantes não iniciados (tabelas acima).

**Dificuldades.**
- Cartão bloqueado com o rádio ativo: não era o cartão nem os fios de dados. Qualquer pico de
  corrente no módulo (impulso de reset do ecrã ou arranque do rádio) o deixava sem resposta até
  desligar a alimentação; com o Vin a 3,3 V, o regulador do módulo não tinha margem. Resolvido com
  o Vin a 5 V.
- Bloqueio da inicialização do Wi-Fi (watchdog, BLE sem resposta): só acontecia com o cartão a
  funcionar, porque a leitura do backlog atrasava o arranque do Wi-Fi até coincidir com a
  inicialização do BLE. Resolvido com a nova ordem de arranque (afeta RNF1).
- A versão de teste sem light-sleep de 21/11 ficou gravada na placa (a reposição do sdkconfig não
  forçou a recompilação). Resolvido; a evidência do RF1 foi refeita.
- Fio do DHT20 com mau contacto: resolvido trocando os fios.
- Ecrã com BLE:LIG num reencontro já cifrado e autenticado: com o emparelhamento guardado, o NimBLE
  entrega o evento de cifra antes do de ligação, que repunha o estado. Resolvido.
- Os tempos entre parênteses na consola (relógio dos logs) ficam ~10 % atrás do uptime_ms do JSON
  ao fim de alguns minutos, provavelmente por o relógio dos logs não ser totalmente compensado depois
  do light-sleep. Não afeta as leituras (ts e uptime_ms vêm do relógio do sistema, RF4'); nas
  evidências, a consola e o broker são alinhados pelo tempo do PC. Por investigar.
- Erro de ligação ao acrescentar o CoAP (mbedtls_ssl_cookie_free em falta): a biblioteca CoAP
  precisa do suporte de DTLS do mbedTLS mesmo para coap://. Resolvido com
  CONFIG_MBEDTLS_SSL_PROTO_DTLS em sdkconfig.defaults.
- Medição de consumo com o PPK2 ainda por fazer (RF11).

**Verificações efetuadas.** Com o Vin a 5 V e a nova ordem de arranque: cartão montado, backlog de
652 mensagens lido, leituras gravadas e nenhum erro com o Wi-Fi e o BLE ativos; Wi-Fi e MQTT
ligados sem bloqueio; light-sleep ativo (rf4-rnf1-consola.log). Período de 2,000 s com light-sleep:
ts e uptime_ms a avançar 2000 ms, 22 mensagens seguidas sem falhas nem duplicados
(rf1-periodo-mqtt.log). Fila persistente: hotspot desligado ~60 s e placa reiniciada sem rede; as 29
leituras pendentes sobreviveram ao reinício e todas as leituras foram entregues por ordem, com 4
duplicados reenviados (rf17-rf5-rf4-fila.log). Battery Service lido do PC sem emparelhamento (100 %) e
escrita sem emparelhamento recusada por falta de autenticação (rf19-rf9-ble.txt); simulação pelo nRF
Connect: 25 %, descarga de 1 % a cada 10 s e regresso aos 100 % no campo battery (rf19-bateria-mqtt.log);
depois de reiniciar a placa, reencontro cifrado e autenticado sem nova passkey (rf9-bond-consola.log).
URI mudado por BLE em execução de mqtt:// para ws:// e de volta: 150 leituras seguidas, sem falhas,
duplicados nem trocas de ordem, e o primeiro teste do ws:// (rf13-rf5-transporte.log).
CoAP com o servidor Californium: 31 leituras entregues por POST CON e confirmadas, sem reenvio no
regresso ao MQTT e sem duplicados (rf12-rf5-coap.log). Servidor CoAP inalcançável: retransmissões
esgotadas ao fim de ~79 s, servidor dado como inalcançável, pending a subir até 44 e as 45 leituras
pendentes entregues por ordem no regresso ao MQTT (rf12-rf17-coap-falha.log). Recurso observável
subscrito do PC na mesma rede: 31 notificações CON seguidas, uma a cada 2 s (rf14-observe.log).
As evidências do CoAP são da versão anterior ao ping. Compilação sem erros nem avisos, também com
o RF7' e o ping do CoAP, que não chegaram a ser testados no hardware.

**Divisão de trabalho.** Trabalho repartido em partes iguais.

**Utilização de ferramentas de geração assistida.** Assistente de IA generativa utilizada no apoio
ao diagnóstico no hardware, na correção da ordem de arranque, na fila persistente, no transporte CoAP,
na configuração em execução e na documentação.

**Trabalho previsto para a semana seguinte.** Testar o RF7' no hardware, com o broker Mosquitto
local, e repetir os testes do CoAP com o ping, o que fecha o âmbito mínimo da v2.0. Seguir com o
coaps:// com DTLS e PSK (RF15, que fecha o RF12). Medição de consumo com o PPK2 sobre a tag v1.0
(RF11; referência do RNF8). Testar as cores do LED (RF3) e os tempos de resposta (RNF3).

### Semana 6 (30/11 a 06/12)

**Requisitos trabalhados:** RF2, RF3, RF4, RF11, RNF1, RNF3, RNF4, RNF5, RNF6, RNF7; v2.0: RF7', RF12,
RF14, RF15, RF16, RF18, RNF6', RNF8

**Trabalho realizado.**
- Teste do RF7' no hardware (03/12) pelo canal de telemetria em MQTT, no broker público
  test.mosquitto.org: nove alterações enviadas para econode/1031/config/set, das quais quatro
  válidas (aplicadas) e cinco inválidas (recusadas com o motivo no eco), e reversão automática de
  um URI sem servidor.
- Teste da reversão de uma alteração feita por GATT: URI escrito com a placa sem Wi-Fi, reposta a
  configuração anterior ao fim de 60 s.
- Primeiro teste no hardware do ping CoAP, no caso de falha: com um URI coap:// para um endereço
  sem servidor, o servidor não foi dado como alcançado e a alteração foi revertida.
- RNF6' (components/config, components/ble): a leitura do URI por GATT devolve o utilizador e a
  palavra-passe substituídos por *** (config_get_telemetry_uri_public); o URI completo só é usado
  pelo transporte. O eco da configuração e os logs já só mostravam o esquema.
- Broker Mosquitto local no PC (ADR 0019): só MQTT sobre TLS 1.2 na porta 8883, CA própria,
  utilizadores econode-1031 (a placa) e operador (painel e testes) e permissões por tópico. CA local
  compilada no firmware (components/telemetry), usada para endereços privados quando o cartão não
  tem ca.pem. Teste do RF7' repetido no broker local.
- Teste da recuperação do config.json depois de um corte de energia (RF7'): opção de compilação só
  para teste (ECONODE_TEST_POWERCUT_STAGE, components/storage) que para a gravação atómica num ponto
  escolhido, para desligar a placa nesse momento.
- Correção do ping CoAP (transport_coap.c): o servidor responde ao ping com RST (RFC 7252), que a
  biblioteca CoAP entrega primeiro como NACK; o servidor era dado como inalcançável e a mudança para
  coap:// era sempre revertida. Um RST a uma mensagem vazia passa a contar como resposta ao ping.
- Testes do CoAP repetidos com o ping, no servidor Californium: recurso observável da telemetria e
  recurso /econode/1031/config (GET observável, PUT recusado).
- RF15 (components/telemetry, components/config, components/ble, ADR 0020): coaps:// com DTLS 1.2 e
  PSK lida do config.json (telemetry.psk_identity e telemetry.psk); escrita da PSK por GATT numa
  característica só de escrita (E0C0DE07), gravada no config.json; PSK tratada como definição de
  rede, com período de teste; recursos da placa só por DTLS na porta 5684, com PUT em
  /econode/1031/config aceite por DTLS. Conjuntos PSK ativados no Mbed TLS (sdkconfig.defaults).
- Servidor e cliente CoAP sobre DTLS com PSK para os testes, no PC (tools/coaps, python-mbedtls).
- Medição de referência da v1.0 com o PPK2 (04/12, RF11 e referência do RNF8): placa inteira na entrada
  de 5 V, período 60 s, BLE a anunciar sem ligação: 20,10 mA de média; limite do RNF8 0,30 × 20,10 =
  6,03 mA (docs/energia.md, tools/energia).
- Evidências do RF18 (leituras pendentes no ecrã), do RF3 (vídeo do LED), do RNF3 (tempos de resposta)
  e do RNF7 (dependências entre módulos); RF2, RF11, RNF1, RNF5 e RNF6 validados com as evidências já
  existentes (05/12).
- RF3 (components/status): o provisionamento (azul) passa à frente do erro de rede (vermelho) (ADR 0022).
- RF4: readings.csv e ops.log copiados do cartão e cruzados com os registos MQTT pelo seq e com o teste
  de provisionamento; o ops.log não tem credenciais (rf4-cartao.txt).
- RNF4: descrição da interface (ecrã, LED, potenciómetro, BLE) com o código e as gravações,
  fotografias dos ecrãs de arranque e de provisionamento e teste com um colega que não conhecia o nó
  (cinco tarefas, feitas sem ajuda).
- RNF8, com um programa de teste separado do firmware (tools/energia/teste_deep_sleep): patamar da placa
  em deep-sleep de 3,5 mA, depois de corrigida a causa de um degrau de ~5 mA (rnf8-degrau-led.md), e uma
  janela de rádio por minuto (Wi-Fi, uma mensagem MQTT QoS 1, deep-sleep) com 4,97 mA de média
  (rnf8-janela-radio.md).
- RF16 (06/12): mqtt://, ws://, coap:// e coaps:// medidos com o firmware v2 e os servidores no PC:
  bytes por leitura em capturas no PC, restabelecimento depois de parar o servidor 30 s e energia por
  leitura com o PPK2 (rf16-transportes.md, tools/energia/energia_por_envio.py e dtls_handshake.py).
- Painel Node-RED para a demonstração (tools/painel): gráficos, estado, eco da configuração, botões
  que publicam em config/set (RF7'), verificação do seq (RF17) e tempo desde a última leitura;
  testado com a placa.
- Relatório final (docs/relatorio), data em todos os ADR e estado final do RNF8 no README.

**Decisões tomadas.** O primeiro teste do RF7' foi feito no broker público, onde qualquer cliente
pode publicar em config/set; o canal de configuração passa a usar o broker local, onde só o
utilizador operador o pode fazer (ADR 0019). A CA do broker local foi compilada no firmware em vez de
ir só no cartão, porque o cartão não era legível no PC; não é um segredo, e um ca.pem no cartão
continua a ter prioridade. A CA local só é usada para endereços privados, para os brokers públicos
com mqtts:// continuarem a funcionar com as CA públicas. A palavra-passe da placa fica dentro do URI
no config.json do cartão: não é legível por nenhuma interface (RNF6'), mas é legível com o cartão
na mão. A PSK do coaps:// é escrita por GATT e gravada no config.json, de onde é lida (RF15), porque
o cartão não é legível no PC; com coaps:// os recursos da placa deixam de ser servidos em claro e as
alterações por CoAP passam a ser aceites, só por quem tem a PSK (ADR 0020). O Message Buffer e o seu
dimensionamento mantêm-se na v2.0 (ADR 0021). A cor de provisionamento passa à frente da de erro de rede,
porque a falha de rede é consequência das credenciais em falta e o azul é o que indica ao operador que
deve ligar por BLE (ADR 0022). Para o RNF8: a linha de dados do LED fica em baixo 1 ms antes da primeira
mensagem depois de cada acordar, e a placa religa ao ponto de acesso e ao canal guardados, sem procurar
redes; em deep-sleep o BLE não anuncia, diferença de cenário em relação à referência da v1.0. O RNF8
fica em curso, sem passar estas técnicas para o firmware v2 (estado descrito acima). No coaps://, as
cifras ficam como estão: a placa oferece várias e o servidor escolheu
TLS_ECDHE_PSK_WITH_AES_256_CBC_SHA384, medido no RF16; limitar a CCM_8 obrigaria a repetir o RF15.

**Estado dos requisitos no fim da semana.** Validados: RF1 a RF11 e RNF1 a RNF7. v2.0: validados RF4', RF5', RF7', RF9', RF12, RF13, RF14, RF15, RF16, RF17, RF18, RF19 e
RNF6'; em curso RNF8 (tabelas acima).

**Dificuldades.**
- Primeira tentativa do teste sem Wi-Fi (hotspot desligado, erro 201 de rede não encontrada): a
  escrita do URI por GATT ficou em período de teste e foi revertida. Serviu de evidência da
  reversão; o teste foi repetido com o hotspot ligado.
- O eco da configuração é por vezes publicado duas a quatro vezes seguidas. Não afeta o
  funcionamento (é o mesmo conteúdo, retido). Por investigar.
- Ping CoAP sempre dado como sem resposta com um servidor real (ver acima); não tinha sido
  apanhado porque o ping só tinha sido testado sem servidor. Resolvido.
- O PC voltou sozinho à rede de casa durante os testes, deixando a placa sem broker;
  ligação ao hotspot refeita à mão.
- O cartão não foi lido no PC, o que impediu copiar o ca.pem; resolvido com a CA compilada.
- Os primeiros cortes de energia não ficaram na consola: a placa arranca antes de o PC voltar a
  abrir a porta série. O firmware de teste espera 3 s antes da recuperação.
- coaps:// sempre revertido: com a libcoap 4.3.5 e o Mbed TLS, um handshake de cliente concluído
  não gera nenhum evento. Encontrado com uma compilação de diagnóstico com os logs da libcoap;
  resolvido verificando o estado da sessão e enviando um ping CoAP dentro dela.
- Um observador que sai sem cancelar e um handshake falhado na porta da placa eram tratados como
  perda do servidor da placa. Resolvido: só contam as falhas da sessão cliente da placa.
- O servidor DTLS de teste no PC não funcionava em Windows com sockets (segundo socket na mesma
  porta); reescrito com uma só socket e os buffers do python-mbedtls.
- O telemóvel emparelhado não mostrava a nova característica E0C0DE07 (lista de serviços guardada);
  resolvido esquecendo o dispositivo e emparelhando de novo.
- As duas primeiras medições de referência foram feitas com o telemóvel ligado por BLE sem o saber
  (ligação de 30 ms); repetidas sem ligação.
- Depois do primeiro deep-sleep, a placa consumia mais ~5 mA, a dormir e acordada. Medições sem cartão
  e com variantes do programa de teste excluíram o cartão e a linha do LED a flutuar; um teste com uma
  cor conhecida mostrou que o LED lia um bit a mais na primeira mensagem depois de acordar e ficava
  verde. Resolvido com a linha em baixo 1 ms antes dessa mensagem.
- Um URI escrito por GATT com mais de 20 bytes chegou cortado sem pedir um MTU maior no telemóvel; a
  alteração foi revertida ao fim de 60 s e repetida depois de pedir o MTU.
- RF16: a primeira captura no PC, sem filtro, encheu 512 MB e ficou inutilizável; refeita com filtro
  pelo IP da placa. A captura regista cada pacote várias vezes; as cópias são descontadas no script.
- RF16: a corrente de repouso variou com a rede (34,0 e 42,4 mA em duas gravações do mesmo mqtt://),
  mais do que entre transportes; resolvido repetindo a gravação do mqtt:// no fim.
- RF16: o coaps:// demora 74 a 105 s a recuperar de um reinício do servidor, porque a placa só deteta a
  sessão DTLS perdida quando as retransmissões se esgotam. Registado, não corrigido.

**Verificações efetuadas.** Pelo MQTT: period_s 5 e depois 2 aplicados, com a telemetria a passar a
5 s e a 2 s; period_s 0, ssid e password, texto que não é JSON e um URI http:// (junto com
period_s 2, que não foi aplicado) recusados, com o motivo no eco; mudança do URI para ws:// e de
volta para mqtt://, confirmadas pelo servidor em menos de 2 s; URI coap:// sem servidor revertido
para mqtt:// ao fim de 60 s. Eco em econode/1031/config retido no broker (recebido por um cliente
ligado depois). Pelo GATT: URI escrito sem Wi-Fi revertido ao fim de 60 s e, com Wi-Fi, confirmado
(rf7-config-mqtt.log). URI com credenciais (porto 1884 do test.mosquitto.org) escrito por GATT:
ligação ao broker confirmada e leitura devolvida como mqtt://***@test.mosquitto.org:1884, sem as
credenciais na consola nem no eco (rnf6-uri-mascarado.txt). Broker local: cliente anónimo e
palavra-passe errada recusados, a placa não pode publicar em config/set e o operador não pode
publicar telemetria; placa ligada por mqtts:// com a CA compilada, as mesmas alterações válidas e
inválidas com o mesmo resultado, e um URI com palavra-passe errada recusado pelo broker e revertido
ao fim de 60 s (rf7-mosquitto-local.log). Corte de energia com o ficheiro temporário escrito a
meio: temporário descartado e configuração anterior carregada; corte depois de apagado o antigo e
antes da mudança de nome: mudança concluída e configuração nova carregada (rf7-corte-energia.log).
CoAP com o ping corrigido: mudança para coap:// confirmada em ~1 s; notificações CON da telemetria
a cada leitura; GET observável em /econode/1031/config, PUT recusado com 4.03 e período alterado por
GATT notificado ao observador; reinício durante o período de teste do coap:// com regresso ao
mqtts:// e as leituras retidas entregues (rf12-rf14-coap-ping.log). coaps://: sem PSK, alteração
revertida ao fim de 60 s; com a PSK, handshake e ping confirmados em ~2 s e 128 leituras seguidas
confirmadas com 2.04, sem falhas nem duplicados; recursos da placa por DTLS com GET observável e PUT
aceite (2.04) ou recusado (4.00) com o motivo no eco; chave errada recusada no handshake e sem
resposta a CoAP em claro; PSK errada escrita por GATT revertida ao fim de 60 s, com as leituras
retidas entregues depois; URI mudado de volta para mqtts:// por PUT sobre coaps:// (rf15-coaps-psk.log).
A PSK só aparece como escrita no nRF Connect, sem leitura, e na consola e no eco só o tamanho e o
indicador psk_configured (rnf6-uri-mascarado.txt).
Medições de consumo com SHA-256 de cada gravação e com cada mensagem confirmada no registo do broker
(rf11-v1.0-placa-5v.md, rnf8-janela-radio.md). Deep-sleep: 3,49 → ~8,5 mA a partir do segundo ciclo
antes da correção, 3,5 mA em todos os ciclos depois (rnf8-degrau-led.md). Janela de rádio por minuto:
6,115 mA sem e 4,965 mA com o religar ao ponto de acesso guardado (limite 6,03 mA).
RF16: bytes ↑/↓ por leitura 681/237 (mqtt://), 851/415 (ws://), 263/41 (coap://) e 345/121
(coaps://, mais 1046/905 de handshake por sessão), conferidos com os tamanhos calculados a partir do
código; restabelecimento em 0 a 8 s (mqtt://, ws://, coap://) e 74 a 105 s (coaps://), sem leituras
perdidas; média de 40,7 a 42,6 mA nos quatro transportes, sem diferença mensurável entre eles. Painel
com a placa no test.mosquitto.org: gráficos, alteração do período pelos botões e contagem do seq sem
falhas depois de desligar o hotspot. Compilação limpa a partir do sdkconfig.defaults sem erros nem
avisos (41 % da partição livre).

**Divisão de trabalho.** Trabalho repartido em partes iguais entre Rodrigo Lopes (113811) e Afonso Vieira (112822), 50 % cada.

**Utilização de ferramentas de geração assistida.** Assistente de IA generativa utilizada no apoio
aos testes no hardware e na documentação.

**Trabalho previsto para a semana seguinte.** Entrega da versão final (tag v2.0) e demonstração. O
RNF8 fica em curso.
