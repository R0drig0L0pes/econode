# Estratégia de redução de consumo (RF11)

Decisão e alternativas: [ADR 0011](adr/0011-estrategia-energia.md).

## O que está implementado

| Medida | Onde | Efeito esperado |
|---|---|---|
| DFS 40–160 MHz + light-sleep automático (tickless idle) | `power` | o chip dorme sempre que todas as tarefas estão bloqueadas |
| CPU desligado no light-sleep; código do sono em IRAM | `sdkconfig.defaults` | menor corrente a dormir; transições mais curtas |
| Rádio BLE dorme entre eventos (`BT_LE_SLEEP_ENABLE`, `MAC_BB_PD`) | `sdkconfig.defaults` | permite light-sleep com BLE ativo |
| **Tarefas acordadas só por eventos** (notificação do databus) | `databus`, `display`, `telemetry`, `ble` | ~21 wake-ups/s a menos sem atividade (ADR 0015) |
| Ecrã redesenhado só quando o conteúdo muda; SPI a 15 MHz | `display` | poucos redesenhos de ~14 ms |
| Potenciómetro lido a 1 s quando parado (100 ms ao rodar) | `backlight` | |
| **Leituras escritas no cartão em lotes** (30 s / 16 linhas) | `datalog` | ~15× menos operações FAT a 2 s |
| Wi-Fi em modem sleep máximo (`WIFI_PS_MAX_MODEM`, 1 beacon em 3) | `telemetry` | rádio Wi-Fi acorda menos vezes (medido: não acontece, ver abaixo) |
| Anúncios BLE a 1 s (100 ms só em provisionamento) | `ble` | ~10× menos anúncios |
| Ligação BLE a 100–200 ms com latência 4 | `ble` | ~1 acordar do rádio por segundo ligado |
| Keep-alive MQTT de 30 s e publicação só quando há amostra | `telemetry` | sem tráfego desnecessário |
| Retroiluminação por PWM, desligada abaixo de 3 % | `backlight` | até ~25 mA poupados |
| LED de estado a 10 % de intensidade | `status` | |
| Compilação `-O2` | `sdkconfig.defaults` | menos tempo acordado para o mesmo trabalho |
| Período por omissão de 2 s (autoaquecimento do DHT20) | `config.json` | |

Verificado no código do ESP-IDF 6.1: nenhum driver usado segura um *PM lock* fora das transações
(SPI, I²C, ADC; o `led_strip` ativa o RMT só durante cada atualização), por isso nada impede o sono.

## Interfaces de gestão de energia usadas (ESP-IDF 6.1)

A especificação v2.0 (secção 5) pede que se identifiquem as interfaces efetivamente usadas, porque o
ESP-IDF 6.0 reviu as de baixo consumo. Lista verificada no código e nos cabeçalhos do ESP-IDF 6.1
instalado (`esp_sleep.h`, `driver/gpio.h`).

**Firmware do EcoNode.** O sono é todo automático; o firmware não chama nenhuma função `esp_sleep_*`.

| Interface | Onde | Para quê |
|---|---|---|
| `esp_pm_configure()` com `esp_pm_config_t` (`max_freq_mhz`, `min_freq_mhz`, `light_sleep_enable`) | `power.c` | DFS e light-sleep automático |
| `CONFIG_PM_ENABLE`, `CONFIG_FREERTOS_USE_TICKLESS_IDLE`, `CONFIG_PM_POWER_DOWN_CPU_IN_LIGHT_SLEEP`, `CONFIG_PM_SLP_IRAM_OPT`, `CONFIG_PM_RTOS_IDLE_OPT` | `sdkconfig.defaults` | ativam e afinam o light-sleep automático |
| `CONFIG_BT_LE_SLEEP_ENABLE`, `CONFIG_ESP_PHY_MAC_BB_PD` | `sdkconfig.defaults` | o rádio BLE dorme entre eventos |
| `esp_wifi_set_ps(WIFI_PS_MAX_MODEM)` e `wifi_config_t.sta.listen_interval` | `telemetry.c` | modem sleep do Wi-Fi |
| `gpio_sleep_sel_dis()` | `board.c` | mantém a configuração dos pinos do ecrã, do cartão e do LED durante o light-sleep |
| `ledc_channel_config_t.sleep_mode = LEDC_SLEEP_MODE_KEEP_ALIVE` (recurso: `LEDC_SLEEP_MODE_NO_ALIVE_NO_PD`) | `backlight.c` | PWM da retroiluminação a funcionar durante o light-sleep |

**Programa de teste de deep-sleep** (`tools/energia/teste_deep_sleep`):

| Interface | Para quê |
|---|---|
| `esp_sleep_enable_timer_wakeup()` | despertar por temporizador |
| `esp_deep_sleep_start()` | entrar em deep-sleep |
| `gpio_hold_en()` / `gpio_hold_dis()` | manter o nível dos pinos do ecrã e do cartão durante o deep-sleep |

**O que mudou no ESP-IDF 6.0** (guia de migração `release-6.x/6.0/system`) e não é usado:
- `esp_sleep_get_wakeup_cause()`, que devolvia uma só causa, está marcada como obsoleta. A
  substituta é `esp_sleep_get_wakeup_causes()`, que devolve um mapa de bits com todas as causas
  simultâneas (testar com `causes & BIT(ESP_SLEEP_WAKEUP_TIMER)`, por exemplo).
- `esp_deep_sleep_enable_gpio_wakeup()` e `gpio_deep_sleep_wakeup_enable()` foram removidas. As
  substitutas, `esp_sleep_enable_gpio_wakeup_on_hp_periph_powerdown()` e
  `gpio_wakeup_enable_on_hp_periph_powerdown_sleep()`, servem tanto o deep-sleep como o light-sleep
  com o domínio de periféricos desligado. Só aceitam pinos com função RTC.

Muitos exemplos e tutoriais anteriores ao 6.0 usam as interfaces
antigas. Se o firmware da v2.0 passar a usar deep-sleep (RNF8), esta tabela é atualizada com as
interfaces escolhidas no ADR correspondente.

## Porque não deep-sleep

Valores de referência do lab 7 (Tabela 3): Q_ls = 95,81 µC por wake-up de light-sleep,
Q_ds = 7,87 mC por wake-up de deep-sleep, I_ls = 239,19 µA, I_ds = 8,26 µA.

T* = (Q_ds − Q_ls) / (I_ls − I_ds) = (7,870 − 0,096) mC / 230,93 µA ≈ **33,7 s**

O deep-sleep só compensaria para períodos acima de ~34 s, mas desliga os rádios: o nó deixaria de
estar acessível por BLE (RF8–RF10) e teria de voltar a associar-se ao Wi-Fi a cada amostra.

Esta análise é da v1.0 (período de 2 s). Com o período de 60 s do RNF8 o mesmo cálculo favorece
o deep-sleep ([análise de impacto](analise-impacto.md)), e a medição abaixo mostra porquê.

## Medição de referência da v1.0 (RF11, referência do RNF8)

Medido a 04/12/2026 sobre a tag `v1.0` (commit `96f128f`), compilada sem alterações numa *worktree*
separada. O RNF8 pede a medição "na entrada de alimentação": mede-se a **placa inteira**, não só o
módulo.

### Montagem

![Montagem](evidences/rf11-montagem-placa-5v.jpg)

- PPK2 em modo **Source meter a 5000 mV**: VOUT ligado à alimentação de 5 V da placa (fila do Vin do
  módulo do ecrã, que está ligada ao pino 5V), GND a um GND da placa; o VIN do PPK2 fica livre.
- **Jumper J5 colocado** e **nenhum cabo USB na placa**: o PPK2 é a única fonte (o guia da
  DevKitC-1 diz que a alimentação por USB e pelo pino 5V são alternativas exclusivas).
- A medição inclui tudo o que a placa alimenta: módulo ESP32-C6, regulador, LED de alimentação, LED
  de estado, módulo do ecrã e do cartão, DHT20 e potenciómetro.
- Prova de que a placa só recebia energia do PPK2: quando a saída do PPK2 foi desligada (registo da
  aplicação, 17:46:45 a 17:47:07), a placa reiniciou (arranque às 17:47:08, calculado pelo
  `uptime_ms` da telemetria).

### Cenário (repetir igual na v2.0)

| Parâmetro | Valor |
|---|---|
| Período de amostragem | 60 s (escrito por GATT, E0C0DE01) |
| Rede | hotspot do telemóvel; placa 172.20.10.2, PC 172.20.10.3 |
| Telemetria | `mqtt://172.20.10.3:1884`, broker de medição sem TLS nem autenticação (configuração abaixo), suportado pela v1.0 e pela v2.0 |
| BLE | a anunciar, **sem ligação** (Bluetooth do telemóvel desligado durante a gravação) |
| Ecrã | ligado; potenciómetro no mínimo (retroiluminação apagada) |
| Cartão | inserido; fila de envio vazia antes de gravar |
| Gravação | 5 min a 100 kS/s, depois de a placa estabilizar (fila vazia e uma leitura a cada 60 s no broker) |

Configuração do broker de medição (Mosquitto 2.1.4, `mosquitto -c mosquitto-medicao.conf -v`). Usa
a porta 1884 porque o serviço Mosquitto do Windows ocupa a 1883 em localhost; só existe durante as
medições:

```
listener 1884 0.0.0.0
allow_anonymous true
persistence false
log_type all
connection_messages true
# ws:// para o RF16 (comparação entre transportes)
listener 8084 0.0.0.0
protocol websockets
```

### Resultado

| Gravação | Corrente média | Evidência |
|---|---|---|
| **Placa inteira, BLE sem ligação** | **20,10 mA** | [rf11-v1.0-placa-5v.md](evidences/rf11-v1.0-placa-5v.md), [.png](evidences/rf11-v1.0-placa-5v.png), [broker](evidences/rf11-v1.0-placa-5v-broker.log), [aplicação](evidences/rf11-v1.0-placa-5v-app.png) |

Médias por minuto: 19,73 / 20,14 / 19,77 / 19,50 / 21,37 mA. A aplicação do PPK2 indica 21,38 mA para
o último minuto, o mesmo valor que a análise do ficheiro dá (21,37 mA).

**Limite do RNF8** (D = 1, L = 30 %): a v2.0 tem de consumir no máximo **0,30 × 20,10 = 6,03 mA**
no mesmo cenário.

### Perfil de consumo

| Patamar | Tempo | Carga | Estado do sistema |
|---|---|---|---|
| ~10,5 mA | 65 % | 34 % | chip em light-sleep; o resto é a placa (LEDs, regulador, ecrã, cartão, sensor) |
| ~21 mA | 26 % | 28 % | CPU acordado, rádio desligado |
| ~87 mA | 8,5 % | 37 % | rádio Wi-Fi a receber um beacon (cerca de 2–5 ms) |
| ~240 mA | 0,1 % | 1,4 % | transmissão: envio da leitura e keep-alive MQTT |

Observações:
- **O Wi-Fi acorda em todos os beacons** (intervalo medido 102,4 ms, 10,3 por segundo), apesar de
  `WIFI_PS_MAX_MODEM` com `listen_interval` 3: a poupança esperada de "1 beacon em 3" não acontece.
  A receção dos beacons é o maior consumidor (37 % da carga).
- **O envio de uma leitura custa pouco**: as transmissões são 1,4 % da carga. Com período de 60 s o que
  pesa é manter o rádio e a ligação ativos, não enviar dados.
- O patamar de repouso da placa (10,1 mA) já está acima do limite do RNF8 (6,03 mA): na v2.0 não chega
  dormir melhor em light-sleep. É preciso deep-sleep com janelas de rádio e desligar os periféricos
  entre janelas. O LED de alimentação e o regulador da DevKitC-1 não se desligam por software; o
  consumo da placa em deep-sleep deve ser medido cedo.

### Efeito de uma ligação BLE

As duas primeiras gravações foram feitas com o telemóvel ligado por BLE, sem o saber: o telemóvel
fica ligado depois de escrever a configuração, com intervalo de ligação de 30 ms. Ficam como dados
de uma ligação ativa, não como referência.

| Gravação | Corrente média | Evidência |
|---|---|---|
| Placa inteira, telemóvel ligado | 27,92 mA | [rf11-v1.0-placa-5v-ligacao-ble.md](evidences/rf11-v1.0-placa-5v-ligacao-ble.md) |
| Só o módulo (J5, modo amperímetro), telemóvel ligado | 22,83 mA | [rf11-v1.0-modulo-j5-ligacao-ble.md](evidences/rf11-v1.0-modulo-j5-ligacao-ble.md) |

A causa foi confirmada com uma gravação de 60 s em que a ligação foi aberta e fechada à mão
([rf11-v1.0-ble-ligacao.png](evidences/rf11-v1.0-ble-ligacao.png), dados por segundo em
[.csv](evidences/rf11-v1.0-ble-ligacao.csv)):

| Fase | Picos acima de 150 mA | Corrente média |
|---|---|---|
| A anunciar (0–19 s) | ~1 por segundo (anúncio a 1 s, como no código) | 20,5 mA |
| Ligado (25–39 s) | ~30 por segundo (um evento de ligação a cada 30 ms) | 29,6 mA |
| A anunciar outra vez (44–59 s) | ~1 por segundo | 21,2 mA |

Os instantes de ligação e de fim de ligação marcados no gráfico foram lidos no próprio traço.

### Gravações e reprodução

Os ficheiros `.ppk2` (8 a 39 MB) não estão no repositório. A impressão SHA-256 de cada um permite
confirmar que os números vêm do ficheiro original:

| Ficheiro | Conteúdo | SHA-256 |
|---|---|---|
| `ppk2-20261204T181110.ppk2` | referência, placa inteira | `1f6bcbbb816bc6ae038600b6c3c63b4e77305f61362c0ca8e5e263441c585e86` |
| `ppk2-20261204T175724.ppk2` | placa inteira, telemóvel ligado | `f1961885bc5396088b3e3842f82b3b1eaaba846996b6f6661294e9cc9b6d4fe9` |
| `ppk2-20261204T173844.ppk2` | módulo (J5), telemóvel ligado | `35e2c0994f45c02e0a4f1f9e4eb116e8a545ac6b30a052712f2d11a46fe98f94` |
| `ppk2-20261204T180329.ppk2` | teste da ligação BLE | `693b2df54dc2c759f2583dbe754e9fe8239eb537b3eb4f16d530a09ba96e165c` |

Para reproduzir (Python com `numpy` e `matplotlib`):

```
python tools/energia/analisar_ppk.py ppk2-20261204T181110.ppk2 rf11-v1.0-placa-5v "v1.0, placa inteira" --broker mosquitto.log
python tools/energia/eventos_por_segundo.py ppk2-20261204T180329.ppk2 rf11-v1.0-ble-ligacao "teste BLE" --mark "20:ligação" --mark "41:fim"
```

O primeiro gera o gráfico e o resumo (média, patamares, eventos, SHA-256); com `--broker` marca no
traço as leituras recebidas pelo broker (registo do `mosquitto -v`), uma verificação independente de
que a placa estava a funcionar normalmente. O segundo mostra, segundo a segundo, a corrente média e
os eventos de rádio.

Autonomia estimada com bateria de 2000 mAh: `autonomia (h) = 2000 / I_média (mA)`, cerca de 100 h
(4 dias) para a v1.0 neste cenário.
