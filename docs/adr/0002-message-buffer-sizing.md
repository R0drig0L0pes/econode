# ADR 0002 — Message Buffer da tarefa de aquisição: dimensionamento e comportamento quando cheio

Data: 15/11/2026

## Contexto
O mecanismo sorteado para entregar as amostras da tarefa de aquisição é o **Message Buffer** (opção B). Um message buffer do FreeRTOS:
- guarda mensagens de tamanho variável, cada uma precedida de um cabeçalho de `sizeof(size_t)` bytes
  (4 bytes no ESP32-C6) com o comprimento;
- só é seguro com **um escritor e um leitor** (sem exclusão mútua adicional);
- não permite ao escritor descartar a mensagem mais antiga (só o leitor retira mensagens).

A amostra (`sample_t`, `databus.h`) ocupa 24 bytes, logo cada mensagem ocupa 28 bytes.

## Decisão
1. Escritor único: a tarefa de aquisição, via `databus_publish()`. Leitor único: a tarefa
   dispatcher, que reencaminha para uma fila por consumidor (ver ADR 0003).
2. Capacidade: 8 mensagens = 8 × 28 = 224 bytes. Pior caso considerado: período mínimo de 1s e o dispatcher impedido de correr durante vários segundos (p. ex. tarefas de maior prioridade ou rajada
   de Wi-Fi/BLE). Como o dispatcher apenas copia para filas com timeout 0, em funcionamento normal o
   buffer nunca tem mais de uma mensagem; 8 mensagens dão uma margem de ~8 s ao período mínimo, e o
   custo em RAM é desprezável.
3. Envio com timeout 0. Se não houver espaço, a amostra **mais recente é descartada**, é
   incrementado um contador global e o campo `dropped` da próxima amostra aceite indica quantas se perderam. Juntamente com `seq`, isto torna as perdas visíveis em todos os destinos (cartão,
   telemetria). A tarefa de aquisição nunca bloqueia, pelo que o período de amostragem é mantido.

## Alternativas consideradas
- Bloquear o escritor até haver espaço: viola RNF1 e desloca o período de amostragem.
- Descartar a mais antiga:** exigiria que o escritor lesse do buffer, violando a regra de um leitor.
- Buffer maior (ex. 64 mensagens): só adia o problema; quem tem de absorver atrasos longos
  (falhas de rede) é o consumidor de telemetria, com armazenamento no cartão.

## Consequências
- Validar na semana 2: o arranque regista a dimensão do buffer, e um teste que atrasa o dispatcher
  deve mostrar perdas a partir da 9.ª amostra, com `dropped` correto (`databus_get_stats()`).
- Se `sample_t` mudar de tamanho, a capacidade em bytes acompanha-a automaticamente
  (`BUFFER_CAPACITY_MSGS * (sizeof(size_t) + sizeof(sample_t))`).
