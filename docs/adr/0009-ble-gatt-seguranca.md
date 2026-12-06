# ADR 0009 — Interface BLE: NimBLE, tabela GATT e segurança

Data: 15/11/2026

## Contexto
RF8–RF10 e RNF6: ESS legível sem emparelhamento; serviço proprietário para consultar e alterar
parâmetros e credenciais; as características que recebem credenciais não podem ser legíveis; todos os valores proprietários têm um campo de versão.

## Decisão
- Pilha NimBLE (mais leve do que o Bluedroid; é a usada no lab 6).
- ESS 0x181A com Temperature 0x2A6E (sint16, 0,01 °C) e Humidity 0x2A6F (uint16, 0,01 %), read + notify, com os valores "desconhecido" 0x8000 / 0xFFFF antes da primeira leitura válida.
- Serviço de configuração com UUID lido do `config.json`; as características usam E0C0DE01…06
  (alinhado com a Questão 10 do lab 6: E0C0DE01 = período). Todos os valores começam por um byte de
  versão (1).
- **Segurança:** LE Secure Connections, Passkey Entry com o código mostrado no TFT
  (`BLE_HS_IO_DISPLAY_ONLY`), bonding guardado na NVS. Escritas exigem ligação cifrada **e**
  autenticada; SSID e palavra-passe são só de escrita; o ESS e o estado não exigem emparelhamento.
- Credenciais em duas fases: escreve-se SSID e palavra-passe (ficam pendentes em RAM) e só o comando 1 as aplica e grava. Assim nunca se grava um par incompleto.
- Funções de acesso não bloqueiam: validam e atualizam a memória; a gravação no cartão é feita pela tarefa `ble`, notificada por bits (regra do lab 6).

## Alternativas consideradas
- `espressif/network_provisioning`: completo, mas esconde o mecanismo que o projeto pede para desenhar, e não cumpre o formato versionado exigido.
- Just Works: sem proteção contra man-in-the-middle; inaceitável para credenciais.

## Consequências
- O provisionamento demonstra-se com o nRF Connect.
- O nome anunciado (`EcoNode-1031`, 12 carateres) + flags + UUID 0x181A ocupam 21 dos 31 bytes.
