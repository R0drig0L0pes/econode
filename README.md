# EcoNode

Nó autónomo de monitorização ambiental, projeto final de Dispositivos Conectados 2026/2027.
Usa uma ESP32-C6-DevKitC-1 com sensor DHT20, ecrã TFT de 0,96" com leitor microSD, LED RGB,
potenciómetro, Wi-Fi (MQTT e CoAP) e Bluetooth LE.

## Grupo

Turma P3, estudantes 113811 e 112822.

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

Copiar sdcard/config.json para a raiz do cartão (FAT32) e preencher o SSID e a palavra-passe.
Se o ficheiro não existir ou não tiver credenciais Wi-Fi, o nó arranca com os valores por omissão e entra em provisionamento por
BLE; a configuração recebida é gravada no cartão. Para usar mqtts:// ou wss:// com um broker de
certificado próprio, colocar também o ca.pem na raiz do cartão.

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
- docs/adr: registos de decisão de arquitetura (0001 a 0018)
- docs/analise-impacto.md: análise de impacto da especificação v2.0
- docs/evidences: evidências dos testes
- sdcard: config.json de exemplo

## Estado dos requisitos

Testes no hardware a 15/11, 21/11 e 26/11; as evidências estão em docs/evidences/.

| Req. | Descrição abreviada | Estado | Evidência de validação |
|---|---|---|---|
| RF1 | Aquisição periódica DHT20 | validado | rf1-periodo-mqtt.log |
| RF2 | Visualização no TFT | funcional |  |
| RF3 | Indicação de estado no LED RGB | em curso |  |
| RF4 | Registo de leituras e log no microSD | funcional |  |
| RF5 | Publicação para servidor de telemetria | validado | rf5-rnf2-mqtt.log, rf5-last-will.log, rf13-rf5-transporte.log |
| RF6 | Brilho do ecrã por potenciómetro | validado | rf6-potenciometro.mp4 |
| RF7 | Configuração a partir de JSON | validado | arranque-consola.log |
| RF8 | GATT Environmental Sensing Service | validado | rf8-ble.txt |
| RF9 | Serviço GATT proprietário de configuração | validado | rf8-ble.txt, rf9-rf10-consola.log |
| RF10 | Provisionamento em campo por BLE | validado | rf9-rf10-consola.log, rf1-rf10-mqtt.log |
| RF11 | Estratégia de redução de consumo | em curso |  |
| RNF1 | Distribuição por tarefas, sem bloqueio mútuo | em curso |  |
| RNF2 | Tolerância a falhas de rede | validado | rf5-rnf2-mqtt.log |
| RNF3 | Tempo de resposta adequado | em curso |  |
| RNF4 | Interface simples e intuitiva | em curso |  |
| RNF5 | Parâmetros alteráveis sem recompilação | funcional |  |
| RNF6 | Práticas de segurança | funcional |  |
| RNF7 | Interfaces públicas e independência entre módulos | funcional |  |

Requisitos da especificação v2.0 (a tabela acima regista o estado da v1.0, tag v1.0; os
requisitos alterados substituem os correspondentes da v1.0):

| Req. | Descrição abreviada | Estado | Evidência de validação |
|---|---|---|---|
| RF12 | Telemetria sobre CoAP (coap://, coaps://) | em curso (coap:// validado; coaps:// com o RF15) | rf12-rf5-coap.log, rf12-rf17-coap-falha.log |
| RF13 | Transporte escolhido pelo URI, mudança em execução sem perdas | validado | rf13-rf5-transporte.log |
| RF14 | CoAP confirmável e recurso observável (RFC 7641) | validado | rf12-rf5-coap.log, rf12-rf17-coap-falha.log, rf14-observe.log |
| RF15 | coaps:// com DTLS e PSK | não iniciado |  |
| RF16 | Comparação medida entre transportes | não iniciado |  |
| RF17 | Nenhuma leitura perdida, entrega por ordem | validado | rf17-rf5-rf4-fila.log |
| RF18 | Leituras pendentes no TFT e na telemetria | em curso (telemetria validada; falta o ecrã) | rf12-rf17-coap-falha.log |
| RF19 | Battery Service BLE e nível na telemetria | validado | rf19-rf9-ble.txt, rf19-bateria-mqtt.log |
| RF4' | Registos com hora UTC e seq; cartão como fila persistente | validado | rf17-rf5-rf4-fila.log |
| RF5' | Entrega só após confirmação (PUBACK, ACK CoAP) | validado | rf17-rf5-rf4-fila.log, rf13-rf5-transporte.log, rf12-rf5-coap.log |
| RF7' | Configuração em execução por GATT e telemetria, com reversão | em curso (implementado; por testar no hardware) |  |
| RF9' | LE Secure Connections com passkey; bonds persistentes | validado | rf19-rf9-ble.txt, rf9-bond-consola.log |
| RNF6' | PSK e credenciais ilegíveis após escrita | não iniciado |  |
| RNF8 | Corrente média ≤ 30 % da v1.0 (período ≥ 60 s) | não iniciado |  |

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

**Decisões tomadas.** ADR 0001 a 0015 em docs/adr/, em particular: dimensionamento do Message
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
