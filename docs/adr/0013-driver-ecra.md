# ADR 0013 — Driver mínimo próprio para o ecrã ST7735 e framebuffer completo

Data: 15/11/2026

## Contexto
O ESP-IDF 6.1 traz drivers `esp_lcd` para ST7789, SSD1306 e outros, mas não para o ST7735S do ecrã.

## Decisão
- Driver próprio em `components/display/st7735.c`: reset, sequência de inicialização
  (SWRESET, SLPOUT, COLMOD 16 bits, MADCTL, INVON, NORON, DISPON), janela e escrita.
- Framebuffer completo de 160×80×2 = 25,6 kB em RAM com capacidade DMA, enviado numa só transação
  (o barramento foi configurado com `max_transfer_sz` para isso). O painel testado usa a ordem de cores BGR. O desenho usa uma fonte 5×7 escalável.
- Offsets, inversão, ordem BGR e rotação configuráveis no `menuconfig`, para a revisão A também
  funcionar sem mudar código.

## Alternativas consideradas
- Desenho por regiões sem framebuffer: menos RAM, mas mais transações e cintilação.

## Consequências
- Um redesenho completo custa ~14 ms de SPI a 15 MHz e só é feito quando o que o ecrã mostra muda ou
  quando muda o minuto do relógio (ADR 0015).
