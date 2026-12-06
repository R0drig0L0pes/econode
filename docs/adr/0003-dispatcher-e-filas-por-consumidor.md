# ADR 0003 — Distribuição de amostras: dispatcher único com uma fila por consumidor

Data: 15/11/2026

## Contexto
Cada amostra tem vários destinos: cartão microSD, ecrã TFT, telemetria e BLE. O message buffer só admite
um leitor (ADR 0002). RNF1 exige que nenhuma tarefa bloqueie outra e RNF7 que os consumidores não dependam
uns dos outros.

## Decisão
O componente `databus` tem uma tarefa *dispatcher* (prioridade logo abaixo da aquisição) que lê o message
buffer e copia cada amostra, com timeout 0, para a fila de cada consumidor registado com
`databus_subscribe()`. Cada consumidor dimensiona a sua fila e consome ao seu ritmo. Se a fila de um consumidor estiver cheia, só esse consumidor perde a amostra (contabilizado por consumidor).

## Alternativas consideradas
- **Callbacks executados pelo dispatcher:** simples, mas uma escrita lenta no cartão atrasaria os restantes consumidores.
- **Event groups / `esp_event`:** adequado a eventos, mas copia dados via heap e obscurece o dimensionamento.
- **A tarefa de aquisição envia diretamente para N filas:** acopla o sensor a todos os consumidores e dispensaria o message buffer exigido.

## Consequências
- Acrescentar um consumidor (ex. um novo transporte pedido pelo cliente) não altera nenhum módulo existente: cria uma fila e regista-a.
- Custo: uma tarefa extra e uma cópia de 24 bytes por consumidor e amostra.
