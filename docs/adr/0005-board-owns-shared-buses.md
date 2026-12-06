# ADR 0005 — Barramentos partilhados e mapa de pinos no componente `board`

Data: 15/11/2026

## Contexto
O cartão microSD e o ecrã TFT partilham o barramento SPI (GP-SPI2); o DHT20 está no barramento I2C.Se um dos módulos funcionais inicializasse o barramento, o outro passaria a depender dele (RNF7).O pino TFTCS tem de estar a nível alto durante a inicialização do cartão.

## Decisão
- O componente `board` inicializa o I2C e o SPI uma única vez (`board_init()`), mantém o TFTCS a nível alto e fornece os *handles* aos restantes módulos.
- Os pinos são definidos no `menuconfig` (*EcoNode board wiring*), com os valores do guião do lab 4 como omissão. São características do hardware, não parâmetros de funcionamento, pelo que não estão sujeitos a RNF5.

## Alternativas consideradas
- **Pinos no ficheiro JSON:** permitiria configurar uma ligação errada sem recompilar, mas o sistema não arranca sem cartão e o cartão está nesse mesmo barramento.
- **`storage` inicializa o SPI e o `display` usa-o:** acopla o ecrã ao módulo de armazenamento.

## Consequências
- O driver `spi_master` do ESP-IDF já serializa as transações de dispositivos diferentes no mesmo barramento. Fica por decidir na semana 3 se é necessário um mutex adicional para operações compostas (p. ex. desenhar um ecrã completo durante uma escrita no cartão).
