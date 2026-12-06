# ADR 0015 — Tarefas acordadas só por eventos, escritas no cartão por lotes e rádios em modo económico

Data: 15/11/2026

Revisto pelo ADR 0016: a telemetria já não acorda a cada 100 ms durante o reenvio; é acordada só por notificações.

## Contexto
O light-sleep automático (ADR 0011) só poupa energia se o CPU ficar de facto sem trabalho. Uma revisão
do código encontrou tarefas que acordavam sem necessidade:

| Tarefa | Antes | Wake-ups por segundo sem nada para fazer |
|---|---|---|
| display | verificava a fila a cada 100 ms | 10 |
| backlight | lia o ADC a cada 150 ms | ~7 |
| telemetry | esperava na fila com timeout de 500 ms | 2 |
| ble | esperava na fila com timeout de 500 ms | 2 |

Além disso, cada amostra provocava uma operação completa no cartão (abrir, escrever, atualizar a FAT,
fechar), e o código era compilado com `-Og` (modo de depuração).

Verificou-se também, no código do ESP-IDF 6.1, que nenhum driver usado segura um *PM lock* fora das
transações: SPI, I²C e ADC só durante a transação, e o `led_strip` 3.1.1 ativa o canal RMT apenas
durante cada atualização do LED.

## Decisão
1. Notificação pelo databus: o dispatcher pode acordar a tarefa de um consumidor com o bit
   `DATABUS_NOTIFY_BIT`. O display, a telemetria e o BLE esperam num único `xTaskNotifyWait()` sem
   timeout (amostra, pedido de configuração, mudança de estado).
2. Display: redesenha só se o que mostra mudou (comparação de um *view model*) ou quando muda o minuto
   do relógio. O número de sequência saiu do ecrã, porque forçava um redesenho por amostra.
3. Backlight: lê o ADC a cada 100 ms durante 3 s após uma mudança, e a cada 1 s com o potenciómetro parado.
4. Registo em lotes: o `datalog` junta as linhas em RAM e escreve-as numa só operação, a cada 30 s ou
   16 linhas (configurável; 0 = uma escrita por amostra).
5. Rádios: Wi-Fi em `WIFI_PS_MAX_MODEM` com `listen_interval` 3; o BLE pede ao telemóvel intervalo de
   100–200 ms com latência 4 depois de ligar.
6. Compilação e sono: `-O2`, código de entrada/saída do sono em IRAM, CPU desligado durante o
   light-sleep; SPI do ecrã a 15 MHz (limite do ST7735S), o que reduz o tempo de envio de um ecrã de ~20 para ~14 ms.

## Alternativas consideradas
- QueueSets do FreeRTOS para esperar em várias filas: exigem `configUSE_QUEUE_SETS` e mais objetos;
  um bit de notificação é mais leve.
- Desenho parcial do ecrã (só as regiões alteradas): menos SPI por atualização, mas mais
  complexidade; com redesenhos raros, o ganho é pequeno.
- QoS 0 na telemetria: evitaria receber o PUBACK, mas perde a garantia de entrega; mantém-se QoS 1.
- Escrever por amostra: mais seguro numa falha de energia, mas uma operação FAT a cada 1–2 s.

## Consequências
- Numa falha de energia perdem-se no máximo 30 s de linhas do `readings.csv`; essas amostras já foram
  publicadas pela telemetria (ou estão no backlog, que continua a ser escrito por mensagem).
- Pacotes recebidos por Wi-Fi podem chegar com até ~300 ms de atraso; o nó quase só transmite.
- O ganho real tem de ser medido com o PPK2, com e sem light-sleep.
