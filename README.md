# EcoNode

Nó autónomo de monitorização ambiental, projeto final de Dispositivos Conectados 2026/2027.
Usa uma ESP32-C6-DevKitC-1 com sensor DHT20, ecrã TFT de 0,96" com leitor microSD, LED RGB,
potenciómetro, Wi-Fi (MQTT) e Bluetooth LE.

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
- telemetry: Wi-Fi, SNTP, MQTT e backlog
- ble: serviço ESS, serviço de configuração e emparelhamento

Outras pastas
- main: ordem de arranque
- docs/adr: registos de decisão de arquitetura (0001 a 0015)
- docs/evidences: evidências dos testes
- sdcard: config.json de exemplo

## Estado dos requisitos

Primeiros testes no hardware a 15/11; as evidências estão em docs/evidences/.

| Req. | Descrição abreviada | Estado | Evidência de validação |
|---|---|---|---|
| RF1 | Aquisição periódica DHT20 | em curso |  |
| RF2 | Visualização no TFT | funcional |  |
| RF3 | Indicação de estado no LED RGB | em curso |  |
| RF4 | Registo de leituras e log no microSD | em curso |  |
| RF5 | Publicação para servidor de telemetria | validado | rf5-rnf2-mqtt.log |
| RF6 | Brilho do ecrã por potenciómetro | em curso |  |
| RF7 | Configuração a partir de JSON | funcional | arranque-consola.log |
| RF8 | GATT Environmental Sensing Service | validado | rf8-ble.txt |
| RF9 | Serviço GATT proprietário de configuração | funcional | rf9-rf10-consola.log |
| RF10 | Provisionamento em campo por BLE | funcional | rf9-rf10-consola.log |
| RF11 | Estratégia de redução de consumo | em curso | |
| RNF1 | Distribuição por tarefas, sem bloqueio mútuo | em curso | |
| RNF2 | Tolerância a falhas de rede | funcional | rf5-rnf2-mqtt.log |
| RNF3 | Tempo de resposta adequado | em curso | |
| RNF4 | Interface simples e intuitiva | em curso | |
| RNF5 | Parâmetros alteráveis sem recompilação | em curso | |
| RNF6 | Práticas de segurança | funcional | rf9-rf10-consola.log |
| RNF7 | Interfaces públicas e independência entre módulos | em curso | |

## Registo de progresso

<!--
Uma entrada por semana, até sexta-feira, num commit "log: semana N" com a tag semana-N.
As entradas anteriores não se alteram.
-->

### Semana 4 (09/11 a 15/11)

**Requisitos trabalhados:** RF1 a RF11, RNF1 a RNF7

**Trabalho realizado.** Inclui o trabalho das semanas anteriores, que ficaram sem entrada.
- Semana 2 (26/10 a 01/11): planeamento, estrutura dos componentes e ADR 0001 a 0005; modelo de
  arquitetura v1.0.
- Semana 3 (02/11 a 08/11): montagem das ligações na breadboard (DHT20, ecrã, cartão,
  potenciómetro) e teste do DHT20.
- Semana 4 (09/11 a 15/11): implementação de todos os módulos: aquisição do DHT20 com Message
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
- Partição da aplicação demasiado pequena para Wi-Fi e BLE: resolvido (partitions.csv com 3 MB).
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

**Divisão de trabalho.** Trabalho repartido em partes iguais: 113811 e 112822 participaram em todas
as partes (50 % cada).

**Utilização de ferramentas de geração assistida.** Assistente de IA generativa usado na geração
do código dos componentes, dos ADR e da documentação, na revisão do código, na análise de erros de
compilação e, nos testes no hardware, na leitura da consola, nos testes BLE e MQTT a partir do PC
e no diagnóstico e correção dos problemas encontrados. O grupo montou o circuito, fez o
provisionamento com o nRF Connect e verificou o ecrã e o LED.

**Trabalho previsto para a semana seguinte.** Validar o período de amostragem com o esp_timer
(RF1), ligar o LITE e o potenciómetro (RF6), testar o LED, o ws:// e o Last Will (RF3, RF5) e as
escritas no cartão com o Wi-Fi ativo (RF4). Medições de consumo com o PPK2 (RF11)
e preparação da demonstração, com evidências em docs/evidences/.
