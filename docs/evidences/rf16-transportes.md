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
| coaps:// | `tools/coaps/servidor_coaps.py` (DTLS com PSK, testes do RF15), porta 5684; PSK escrita em `E0C0DE07` | `coaps://172.20.10.3:5684/econode/1031/telemetry` |

- Bytes: captura no PC com o `pktmon` do Windows, convertida para pcapng e contada com
  `tools/energia/bytes_por_leitura.py` (pacotes IPv4 de e para a placa, agrupados pela porta do servidor).
- Energia: PPK2 na entrada de 5 V, como na referência da v1.0, 300 s a 100 kS/s. O firmware v2 fica
  sempre ligado à rede (nunca desce abaixo de 6 mA), por isso o `janelas_ppk.py` não se aplica: a carga de
  cada envio é medida com `tools/energia/energia_por_envio.py`, que integra a corrente acima do repouso
  (mediana dos 10 s anteriores) numa janela de ±1,5 s e de ±3 s à volta da hora a que o servidor recebeu
  a leitura, e faz o mesmo em janelas de controlo a meio entre leituras; o custo da leitura é a diferença.
  Os primeiros 40 s ficam de fora (arranque da placa, quando há, e leituras em fila).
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

Escritos antes das medições, para conferir com a captura; as diferenças estão explicadas nos resultados. Payload de uma leitura: 194 B (JSON de `rf18-ecra-pendentes.log`; varia uns
bytes com os valores). Cabeçalhos IPv4 20 B, TCP 20 B (sem opções), UDP 8 B.

| Transporte | Leitura enviada (camada da aplicação) | IP ↑ | Confirmação | IP ↓ | Tráfego entre leituras |
|---|---|---|---|---|---|
| mqtt:// | PUBLISH QoS 1: cabeçalho 3 + tópico 2 + 22 (`econode/1031/telemetry`) + id 2 + 194 = **223 B** | 263 B | PUBACK 4 B | 44 B | PINGREQ/PINGRESP (2 B cada) com keepalive de 30 s (`KEEPALIVE_S`; medido: a cada ~15 s), mais ACK TCP |
| ws:// | o mesmo PUBLISH numa trama WebSocket do cliente: + 2 + 2 (comprimento) + 4 (máscara) = **231 B** | 271 B | PUBACK numa trama do servidor: 6 B | 46 B | igual ao mqtt://, com +6 B por trama |
| coap:// | CON POST: cabeçalho 4 + token 4 + Uri-Path 8 + 5 + 10 + Content-Format 2 + marcador 1 + 194 = **228 B** | 256 B | ACK 2.04 com o token: 8 B | 36 B | nenhum (sem ligação) |
| coaps:// | o mesmo POST num registo DTLS (TLS_PSK_WITH_AES_128_CCM_8): + 13 (cabeçalho) + 8 (nonce) + 8 (MAC) = **257 B** | 285 B | ACK em DTLS: 37 B | 65 B | nenhum depois do handshake (uma vez por sessão) |

## Resultados (06/12/2026)

Ficheiros em `docs/evidences/rf16/`: saída dos scripts (`bytes-*.txt`, `restab-*.txt`, `energia-*.txt`,
`dtls-handshake-coaps.txt`) e registos dos servidores (`broker-mqtt-restab.log` com mqtt://,
`broker-ws-restab.log` com ws:// e a segunda gravação de mqtt://, `servidor-coap.log`, `servidor-coaps.log`).
As capturas (pcapng) e as gravações do PPK2 ficam fora do repositório; os SHA-256 estão em
`rf16/sha256-originais.txt`.

### Bytes por leitura

Tamanhos de pacote IP medidos e totais da captura a dividir pelo número de leituras entregues nela (os
totais incluem o tráfego entre leituras).

| Transporte | Leituras na captura | Leitura ↑ (IP) | Confirmação ↓ (IP) | Total ↑ / ↓ por leitura (B) | Tráfego sem leituras |
|---|---|---|---|---|---|
| mqtt:// | 5 | PUBLISH 264 B | PUBACK 44 B | **681 / 237** | PINGREQ 42 B + PINGRESP 42 B a cada ~15 s (23 em 343 s), ACK TCP 40 B |
| ws:// | 6 | cabeçalho WebSocket 48 B + PUBLISH 264 B (1 vez em 6 juntos: 274 B) | PUBACK 46 B | **851 / 415** | o mesmo do mqtt://, com o cabeçalho WebSocket do PINGREQ num pacote à parte (46 B) |
| coap:// | 6 | POST 258 B | ACK 2.04 36 B | **263 / 41** | nenhum (um ping CoAP de 32 B e a resposta na troca de URI) |
| coaps:// | 7 | POST em DTLS 345 B | ACK em DTLS 121 B | **345 / 121** | nenhum; handshake DTLS uma vez por sessão: 8 pacotes, 1046 B ↑ / 905 B ↓ |

Diferenças em relação ao modelo:

- mqtt:// e coap:// batem com o modelo; os 2 B a mais do coap:// vêm do payload (196 B nesta medição).
- ws://: o cliente WebSocket do esp-mqtt envia o cabeçalho da trama (2 + 2 + 4 B de máscara) num segmento
  TCP próprio, antes do PUBLISH; só uma vez em seis saíram no mesmo pacote (274 B, mais 3 B do que o
  modelo, pelo payload).
- coaps://: a placa não usa `TLS_PSK_WITH_AES_128_CCM_8`. O ServerHello dos três handshakes capturados
  (`tools/energia/dtls_handshake.py`) escolhe `TLS_ECDHE_PSK_WITH_AES_256_CBC_SHA384` (0xC038), o primeiro
  dos 14 que a placa oferece; o firmware ativa o PSK mas não limita as cifras. Os tamanhos batem com essa
  cifra: 229 B de CoAP + 48 B de MAC, arredondado a 288 B, + 16 B de IV + 13 B de cabeçalho DTLS + 28 B
  de IP/UDP = 345 B; o ACK: 8 + 48 → 64 + 16 + 13 + 28 = 121 B.

### Restabelecimento

Servidor parado 30 s e reiniciado. Com leituras a cada 60 s, num ensaio em cada três dos transportes sem
DTLS não havia leitura pendente durante a paragem: o tempo medido é só a espera pela leitura seguinte
(marcado com *).

| Transporte | Ensaio 1 (s) | Ensaio 2 (s) | Ensaio 3 (s) | Leituras perdidas |
|---|---|---|---|---|
| mqtt:// | 0,0 | 1,0 | 11,0* | 0 (uma leitura a cada 60 s no registo do broker) |
| ws:// | 1,0 | 19,0* | 1,0 | 0 (idem, 1604 a 2024) |
| coap:// | 5,6 | 19,3* | 7,9 | 0 (seq 10593 a 10600 seguidos) |
| coaps:// | 80 | 105 | 74 | 0 (seq 10706 a 10713 seguidos) |

- mqtt:// e ws://: a placa volta a ligar em ~1 s e entrega a leitura em fila.
- coap://: a leitura pendente é reenviada pelas retransmissões do CON (intervalos crescentes) e chega
  5–8 s depois do arranque.
- coaps://: o servidor reiniciado já não conhece a sessão DTLS e rejeita os registos dela
  (`DTLS failed ... 0x7900` no registo); a placa só abre uma sessão nova (outra porta local) quando as
  retransmissões se esgotam, e entrega então as leituras em fila, duas de cada vez.

### Energia

| Transporte | Gravação | SHA-256 | Média depois dos 40 s (mA) | Mediana (mA) | Carga por envio menos controlo (mC) |
|---|---|---|---|---|---|
| mqtt:// (1.ª) | `ppk2-20261206T145408.ppk2` | `07bfdfe6…214e9f3f`* | 34,02 | 25,2 | 11–15 |
| ws:// | `ppk2-20261206T151948.ppk2` | `c71c9217…8e78f36c` | 42,56 | 38,3 | 26–36 |
| coap:// | `ppk2-20261206T154612.ppk2` | `a852b38e…dfa87f2d` | 41,72 | 39,2 | 20–25 |
| coaps:// | `ppk2-20261206T161234.ppk2` | `051bc187…335dc512` | 40,67 | 38,3 | 6–10 |
| mqtt:// (2.ª) | `ppk2-20261206T162028.ppk2` | `fdf3ae7e…b4ee98bd` | 42,39 | 39,3 | 9–19 |

\* SHA-256 completos em `rf16/sha256-originais.txt`. A carga por envio é a diferença entre as janelas
com leitura e as de controlo, com as duas larguras de janela (mediana e média); 4 ou 5 leituras por
gravação.

O piso de corrente é o mesmo nas cinco gravações (percentil 1 entre 24,1 e 24,8 mA): o ecrã, o cartão e o
potenciómetro não mudaram. O que muda é quanto tempo o rádio fica acordado. A primeira gravação de
mqtt:// apanhou a rede mais calma (mediana 25 mA); a segunda, 1 h 30 min depois e com o mesmo transporte,
deu 42,4 mA, como os outros três.

## Conclusão

- **Bytes:** coap:// é o mais leve (263 B ↑ por leitura) e não tem tráfego entre leituras; coaps:// soma
  82 B por leitura e um handshake de ~2 kB por sessão; mqtt:// e ws:// pagam os pings de keepalive, que
  com 60 s entre leituras pesam mais do que a própria leitura (681 e 851 B ↑ por leitura).
- **Restabelecimento:** mqtt://, ws:// e coap:// recuperam em segundos; coaps:// demora 74–105 s depois de
  um reinício do servidor, porque a placa só deteta a sessão perdida quando as retransmissões se esgotam.
  Nenhum transporte perdeu leituras.
- **Energia:** com o rádio sempre ligado e uma leitura por minuto, o transporte não tem efeito mensurável
  na média: 40,7–42,6 mA nos quatro, e a variação da rede entre duas gravações do mesmo transporte
  (34,0 → 42,4 mA) é maior do que qualquer diferença entre transportes. O custo de uma leitura (≈ 6–36 mC,
  ou seja 0,1–0,6 mA em média a 60 s) é da ordem do ruído do repouso. A escolha do transporte conta pelos
  bytes e pelo restabelecimento; para a energia conta o deep-sleep (RNF8).
