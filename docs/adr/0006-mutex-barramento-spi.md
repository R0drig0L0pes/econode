# ADR 0006 — Mutex de alto nível no barramento SPI partilhado

Data: 15/11/2026

## Contexto
O cartão microSD e o TFT partilham o GP-SPI2. O driver `spi_master` serializa transações individuais, mas uma operação de ficheiro (abrir, escrever, atualizar a FAT, fechar) e o envio de um ecrã completo (janela + comando + 25,6 kB de pixels) são sequências de várias transações.

## Decisão
O componente `board` expõe `board_spi_lock()` / `board_spi_unlock()` (mutex FreeRTOS). O serviço `storage` toma-o em cada operação de ficheiro completa e o `display` em cada atualização do ecrã. Ninguém o toma de forma aninhada, e nunca é mantido durante operações de rede (o backlog da telemetria é lido por lotes, ver ADR 0008).

## Alternativas consideradas
- Só a serialização do driver: funcionaria na maioria dos casos, mas deixa intercalar uma escrita de ficheiro a meio de um envio de ecrã, o que é difícil de raciocinar e de defender.
- Tarefa árbitro do SPI (fila de pedidos): mais código e uma cópia extra de cada frame.
- Barramentos SPI separados: o módulo da Adafruit tem MOSI/SCK comuns ao ecrã e ao cartão.

## Consequências
- O ecrã poderá aguardar algumas dezenas de ms enquanto o cartão escreve, o que é irrelevante para a UI.
- Timeout de 1–2 s: se expirar, a operação falha e é registada, em vez de bloquear para sempre.
