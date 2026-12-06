# ADR 0010 — Estado global do sistema e prioridade das cores do LED

Data: 15/11/2026

## Contexto
O ecrã tem de mostrar o estado da rede e do BLE sem incluir os cabeçalhos desses módulos (RNF7), e o
LED tem de refletir quatro estados (RF3) que podem coexistir (ex.: erro de cartão durante uma
transmissão).

## Decisão
- Componente `status`: estrutura com o estado de sensor, cartão, rede, BLE, provisionamento, código
  de emparelhamento, brilho, relógio e backlog. Os módulos escrevem com setters (que só notificam quando
  o valor muda) e leem uma cópia com `status_get()`. Listeners acordam o ecrã e o BLE.
- Tarefa `led` (prioridade 1) acordada por notificação. Prioridade das cores:
  1. vermelho: sensor sem resposta, cartão ausente, ou broker inacessível após 3 tentativas;
  2. azul: provisionamento;
  3. amarelo: publicação em curso (impulso de 200 ms para ser visível);
  4. verde: normal.
- LED com intensidade baixa (24/255): o LED da placa é muito brilhante e consome.

## Alternativas consideradas
- Event groups do FreeRTOS: só bits; não guardam o passkey, o brilho ou o backlog.
- Cada módulo controla o LED: conflitos entre módulos e acoplamento.

## Consequências
- Acrescentar um estado novo significa um campo e um setter, sem tocar nos módulos que o leem.
