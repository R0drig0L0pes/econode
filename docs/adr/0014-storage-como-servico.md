# ADR 0014 — O cartão como serviço de plataforma; registo de leituras e log como módulos separados

Data: 15/11/2026

## Contexto
Vários módulos precisam do cartão: configuração, log de operações, registo de leituras e backlog da
telemetria. Se o acesso ao cartão estivesse dentro do consumidor de leituras, a telemetria passaria a
depender de outro consumidor (RNF7).

## Decisão
- `storage` passa a ser um serviço de plataforma: montagem, remontagem automática (no máximo a cada
  5 s, por isso um cartão inserido em funcionamento é detetado) e operações por linha/ficheiro, cada uma
  com abrir-escrever-fechar sob o mutex do SPI. Uma falha marca o cartão como perdido no `status`.
- `datalog` é o consumidor que grava `readings.csv`.
- `oplog` é o log de operações (`ops.log`), com fila própria: escrever um evento nunca bloqueia quem o
  regista.

## Alternativas consideradas
- Um único módulo `storage` com tudo: obrigaria a telemetria e a configuração a incluir um consumidor.

## Consequências
- Ficheiros no cartão: `config.json`, `readings.csv`, `ops.log`, `backlog.txt` e, opcional, `ca.pem`.
- Os nomes não são 8.3, por isso os nomes longos do FatFs estão ativos (`CONFIG_FATFS_LFN_HEAP`).
- O cartão funciona a 10 MHz (opção do `menuconfig`): a 20 MHz, com as ligações em breadboard, as escritas de vários setores falham.
