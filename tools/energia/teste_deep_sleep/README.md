# Teste do patamar da placa em deep-sleep (preparação do RNF8)

Programa de medição, separado do firmware do EcoNode. Mede quanto consome a placa inteira com o
ESP32-C6 em deep-sleep, para saber quanto sobra do limite do RNF8 (6,03 mA, ver
[docs/energia.md](../../../docs/energia.md)) para as janelas de rádio.

## O que faz

Cada ciclo:
1. Arranca, apaga o LED de estado (WS2812, GPIO8), faz *reset* ao ecrã e põe-no em
   `DISPOFF` + `SLPIN`, e põe a retroiluminação (LIT, GPIO2) a 0.
2. Fica **3 s acordado** (patamar de referência com o CPU ativo e sem rádio).
3. Entra em **deep-sleep 20 s** por temporizador, com o CS do ecrã, o RST do ecrã e o CS do cartão
   mantidos em alto e o SCLK, o MOSI e o DC mantidos em baixo (`gpio_hold_en`): nenhuma entrada do
   ecrã ou do cartão fica a flutuar.

Por omissão (`LIT_ALTERNATE 0` em `main.c`) o LIT fica a 0 em todos os ciclos. Com
`LIT_ALTERNATE 1`, os ciclos alternam o tratamento da retroiluminação durante o deep-sleep:
- **ciclos ímpares**: LIT mantido a 0;
- **ciclos pares**: LIT largado (entrada sem *pull*), para ver se o módulo do ecrã acende a
  retroiluminação sozinho.

O número do ciclo fica na memória RTC e aparece na consola (nível *Warning*) quando a placa está
ligada por USB.

## Interruptores em `main/main.c`

| Interruptor | Efeito | Resultado |
|---|---|---|
| `LED_PRELOW 1` | GPIO8 em baixo 1 ms antes do primeiro envio ao LED | corrige o degrau de ~5 mA ([rnf8-degrau-led.md](../../../docs/evidences/rnf8-degrau-led.md)) |
| `SD_CS_DRIVEN`, `LED_HOLD`, `RED_PROBE` | variantes usadas para encontrar essa causa | ficam a 0 |
| `RADIO_WINDOW 1` | em vez de 3 s acordado sem rádio, cada acordar liga ao Wi-Fi, publica uma mensagem MQTT QoS 1 em `econode/1031/janela` e dorme até completar `PERIOD_S` (60 s) | [rnf8-janela-radio.md](../../../docs/evidences/rnf8-janela-radio.md) |
| `FAST_RECONNECT 1` | a partir da segunda janela, liga ao BSSID e ao canal guardados, sem procurar redes | |

Com `RADIO_WINDOW 1`, as credenciais do Wi-Fi são lidas do `config.json` do cartão no primeiro arranque
(o cartão tem de estar inserido) e o broker é o de medição, `BROKER_URI` em `main.c`. Correr antes o
broker: `mosquitto -c mosquitto-medicao.conf -v`, com a configuração de [docs/energia.md](../../../docs/energia.md).

## Compilar e gravar

```
cd tools/energia/teste_deep_sleep
idf.py set-target esp32c6
idf.py build
idf.py -p COM3 flash
```

Gravar este programa substitui o firmware do EcoNode; no fim, voltar a gravar o firmware a partir
da raiz do projeto (`idf.py -p COM3 flash`). O `config.json` do cartão não é alterado.

## Medição

Mesma montagem da medição de referência ([docs/energia.md](../../../docs/energia.md)): PPK2 em
*Source meter* a 5000 mV na alimentação de 5 V da placa, jumper J5 colocado, nenhum cabo USB na
placa, cartão inserido.

1. Gravar o programa com a placa no USB e confirmar na consola a linha do ciclo 1.
2. Desligar o USB, ligar o PPK2 e ativar a saída.
3. Gravar **2 min a 100 kS/s** (cerca de 5 ciclos de 23 s: pelo menos dois de cada variante).
4. Guardar o `.ppk2` e analisar com:

```
python tools/energia/analisar_ppk.py <ficheiro>.ppk2 rnf8-deep-sleep "Placa em deep-sleep"
python tools/energia/eventos_por_segundo.py <ficheiro>.ppk2 rnf8-deep-sleep-por-segundo "Placa em deep-sleep"
```

O gráfico por segundo mostra os patamares de cada fase; as médias por fase obtêm-se selecionando
na aplicação do PPK2 um troço de deep-sleep de cada variante (vários segundos, longe das transições).

## O que registar

| Fase | Corrente média (mA) |
|---|---|
| Acordado 3 s (CPU ativo, sem rádio) | |
| Deep-sleep, LIT mantido a 0 | |
| Deep-sleep, LIT largado | |
| Energia de um arranque (carga, mC) | |

Se o deep-sleep com LIT largado for muito maior, o firmware da v2.0 tem de manter o LIT a 0
durante o deep-sleep. O patamar com LIT a 0 é o mínimo da placa: o que sobra até 6,03 mA é o
orçamento das janelas de leitura e de rádio.
