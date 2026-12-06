# ADR 0012 — Armazenamento e proteção das credenciais de rede

Data: 15/11/2026

## Contexto
O enunciado exige que a configuração (incluindo credenciais) esteja no `config.json` do cartão, e que as
credenciais nunca apareçam no ecrã, no log nem em características BLE legíveis (RNF6).

## Decisão
- As credenciais vivem **apenas** no `config.json`: o Wi-Fi usa `WIFI_STORAGE_RAM`, para o driver não
  as duplicar na NVS.
- Só o módulo `config` as guarda; só a `telemetry` (para o driver Wi-Fi) e o `ble` (para as receber)
  lhes acedem. Nenhum módulo regista os valores: apenas "recebido (N bytes)" ou "configurado".
- O ecrã nem sequer lê as credenciais. As cópias temporárias são apagadas com `memset` após o uso.
- Receção por BLE só com ligação cifrada e autenticada (ADR 0009).

## Alternativas consideradas
- NVS cifrada: mais segura, mas contraria o requisito de configuração no cartão. Fica como evolução
  se o cliente a pedir.

## Consequências
- Limitação conhecida e assumida: quem tiver acesso físico ao cartão lê a palavra-passe em claro.
