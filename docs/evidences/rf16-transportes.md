# RF16 — comparação medida entre transportes

Para mqtt://, ws://, coap:// e coaps://, com o firmware v2 sem alterações: bytes por leitura, tempo de
restabelecimento depois de uma falha do servidor e energia por leitura (análise de impacto, RF16).

## Montagem comum

- Firmware v2 da placa; período de 60 s; hotspot do telemóvel; placa 172.20.10.2, PC 172.20.10.3.
- Todos os servidores no PC, para a distância de rede ser a mesma:

| Transporte | Servidor no PC | URI escrito na placa (GATT `E0C0DE04`) |
|---|---|---|
| mqtt:// | broker de medição, porta 1884 (`docs/energia.md`) | `mqtt://172.20.10.3:1884` |
| ws:// | o mesmo broker, listener WebSocket 8084 | `ws://172.20.10.3:8084/mqtt` |
| coap:// | `tools/energia/servidor_coap_medicao.py` (aiocoap), porta 5683 | `coap://172.20.10.3:5683/econode/1031/telemetry` |
| coaps:// | servidor DTLS com PSK dos testes do RF15, porta 5684; PSK escrita em `E0C0DE07` | `coaps://172.20.10.3:5684/econode/1031/telemetry` |

- Bytes: captura no PC com o `pktmon` do Windows, convertida para pcapng e contada com
  `tools/energia/bytes_por_leitura.py` (pacotes IPv4 de e para a placa, agrupados pela porta do servidor).
- Energia: PPK2 na entrada de 5 V, como na referência da v1.0; carga de cada envio com
  `tools/energia/janelas_ppk.py` e média de 300 s com `tools/energia/media_por_segundo.py`.
- Restabelecimento: servidor parado ~30 s e reiniciado; tempo desde o reinício do servidor até à primeira
  leitura confirmada, pela hora do registo do servidor (`tools/energia/restabelecimento.py`, que também
  verifica pelo seq que nenhuma leitura se perdeu).

## Procedimento, por transporte

1. Arrancar o servidor do transporte no PC.
2. Placa por USB: escrever o URI em `E0C0DE04` (no nRF Connect, pedir antes MTU 247); para coaps://,
   escrever antes a PSK em `E0C0DE07`. Confirmar na consola "new network settings confirmed".
3. Bytes: captura com 5 leituras (~5 min).
4. Restabelecimento: parar o servidor 30 s, voltar a arrancá-lo e esperar pela leitura seguinte. Repetir 3 vezes.
5. Energia: trocar o USB pelo PPK2 e gravar 5 min a 100 kS/s.

## Valores esperados, calculados a partir do código

Para conferir com a captura. Payload de uma leitura: 194 B (JSON de `rf18-ecra-pendentes.log`; varia uns
bytes com os valores). Cabeçalhos IPv4 20 B, TCP 20 B (sem opções), UDP 8 B.

| Transporte | Leitura enviada (camada da aplicação) | IP ↑ | Confirmação | IP ↓ | Tráfego entre leituras |
|---|---|---|---|---|---|
| mqtt:// | PUBLISH QoS 1: cabeçalho 3 + tópico 2 + 22 (`econode/1031/telemetry`) + id 2 + 194 = **223 B** | 263 B | PUBACK 4 B | 44 B | PINGREQ/PINGRESP (2 B cada) a cada 30 s de silêncio (`KEEPALIVE_S`), mais ACK TCP |
| ws:// | o mesmo PUBLISH numa trama WebSocket do cliente: + 2 + 2 (comprimento) + 4 (máscara) = **231 B** | 271 B | PUBACK numa trama do servidor: 6 B | 46 B | igual ao mqtt://, com +6 B por trama |
| coap:// | CON POST: cabeçalho 4 + token 4 + Uri-Path 8 + 5 + 10 + Content-Format 2 + marcador 1 + 194 = **228 B** | 256 B | ACK 2.04 com o token: 8 B | 36 B | nenhum (sem ligação) |
| coaps:// | o mesmo POST num registo DTLS (TLS_PSK_WITH_AES_128_CCM_8): + 13 (cabeçalho) + 8 (nonce) + 8 (MAC) = **257 B** | 285 B | ACK em DTLS: 37 B | 65 B | nenhum depois do handshake (uma vez por sessão) |

## Resultados (a preencher)

### Bytes por leitura

| Transporte | Payload da leitura (B) | IP ↑ por leitura (B) | IP ↓ por leitura (B) | Pacotes por leitura | Tráfego sem leituras (keep-alive, pings) |
|---|---|---|---|---|---|
| mqtt:// | | | | | |
| ws:// | | | | | |
| coap:// | | | | | |
| coaps:// | | | | | |

### Restabelecimento

| Transporte | Ensaio 1 (s) | Ensaio 2 (s) | Ensaio 3 (s) | Leituras perdidas |
|---|---|---|---|---|
| mqtt:// | | | | |
| ws:// | | | | |
| coap:// | | | | |
| coaps:// | | | | |

### Energia

| Transporte | Gravação | SHA-256 | Média 300 s (mA) | Carga por envio acima do repouso (mC) |
|---|---|---|---|---|
| mqtt:// | | | | |
| ws:// | | | | |
| coap:// | | | | |
| coaps:// | | | | |

## Conclusão (a preencher)
