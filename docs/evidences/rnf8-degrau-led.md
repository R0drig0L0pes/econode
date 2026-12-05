# RNF8 — degrau de ~5 mA depois do primeiro deep-sleep: causa e correção, 05/12/2026

Programa de teste `tools/energia/teste_deep_sleep` (não é o firmware do EcoNode). Montagem igual à da
medição de referência (`docs/energia.md`): PPK2 em *Source meter* a 5000 mV na entrada de 5 V da placa,
jumper J5, sem USB, 2 min a 100 kS/s. Cada ciclo: 3 s acordado sem rádio e 20 s em deep-sleep.

## Problema

Em `rnf8-patamar-deep-sleep-lit-sempre-0.md` (04/12), o primeiro deep-sleep depois de ligar consumia
3,49 mA e os seguintes ~8,5 mA. Acordada, a placa passava de ~22 para ~28 mA. O degrau de ~5 mA, a
dormir e acordada, punha o repouso acima do limite do RNF8 (6,03 mA).

## Medições

Médias por segundo calculadas com `tools/energia/media_por_segundo.py` (Python sem dependências). Os
`.ppk2` não estão no repositório; as somas SHA-256 identificam cada gravação.

| Gravação | Variante (`main.c`) | Cartão | Deep-sleep 1 → seguintes | Acordado 1 → seguintes | Média 120 s | LED (observado) |
|---|---|---|---|---|---|---|
| `ppk2-20261204T231441` | original | sim | 3,49 → ~8,5 mA | ~22 → ~28 mA | 10,845 mA | não observado |
| `ppk2-20261205T155112` | original | não | 2,8 → 7,9 mA | 21,5 → 27,1 mA | 10,031 mA | apagado 20 s, depois verde |
| `ppk2-20261205T155802` | GPIO8 preso em baixo só no fim do ciclo (¹) | sim | 10,3 → 10,3 mA | 27,9 → 27,9 mA | 13,254 mA | verde desde o início |
| `ppk2-20261205T160836` | `LED_HOLD 1` | sim | 5,1 → 10,2 mA | 23,7 → 29,3 mA | 12,373 mA | verde a partir do 1.º acordar |
| `ppk2-20261205T162008` | **`LED_PRELOW 1`** | sim | **3,5 → 3,5 mA** | **22,2 → 22,2 mA** | **6,730 mA** | apagado |

(¹) Primeira versão do `LED_HOLD`, que só prendia o GPIO8 em baixo antes do deep-sleep. A versão final
também o põe em baixo logo a seguir a apagar o LED.

SHA-256:

```
6262465d9e691e947698d29832ade4d441dc8da953fba8039241f3ed329471e8  ppk2-20261205T155112.ppk2
f55897216bdc87544c5cb80a9a841a9dd8de21c39c13fd9ba7fcace18d0afdbb  ppk2-20261205T155802.ppk2
51ce97442f17c16b6afee8885008a904d7170978fc110ed69c5dd53147f229ef  ppk2-20261205T160836.ppk2
29a4fcd9967ed9689f66150e163fd1f6f537ab9c3506f6d318150fc274c0f41f  ppk2-20261205T162008.ppk2
```

Médias por segundo da gravação com a correção (3 s acordado, 20 s a dormir, cinco ciclos):

```
0:22.2 1:22.2 2:16.5 3:3.5 ... 21:3.5 22:12.7 23:22.3 24:22.2 25:22.2 26:5.5 27:3.5 ... 45:3.5 46:23.5
47:22.2 48:22.2 49:13.5 50:3.5 ... 68:3.5 69:16.2 70:22.2 71:22.2 72:20.7 73:3.5 ... 91:3.5 92:7.6
93:23.2 94:22.2 95:22.2 96:9.7 97:3.5 ... 115:3.5 116:19.1 117:22.2 118:22.2 119:17.9 120:3.5
```

## Teste do vermelho (placa por USB, observação do LED)

Com `RED_PROBE 1`, em cada ciclo o programa envia vermelho (R = 32), espera 1 s e envia preto. A consola
confirma os dois envios sem erro (`led_off: red sent (ESP_OK), clearing in 1 s`).

| Variante | Consola | Visto em cada acordar |
|---|---|---|
| `RED_PROBE 1`, `LED_PRELOW 0` | 16:12:24, 16:12:48 | **verde** ~1 s, depois apagado |
| `RED_PROBE 1`, `LED_PRELOW 1` | 16:15:12, 16:15:36 | **vermelho** ~1 s, depois apagado |

O driver usa a ordem GRB por omissão (`led_strip_rmt_dev.c`, linha 263), por isso o vermelho tinha de
aparecer vermelho. Ver verde significa que o LED leu um bit a mais no início da primeira mensagem depois
de acordar: a mensagem chega deslocada um bit e esse bit fica no bit mais alto do verde, o primeiro
byte. O segundo envio, já com a linha em baixo há tempo suficiente, chega certo.

## Causa

Depois de um acordar de deep-sleep, a linha de dados do WS2812 (GPIO8) não está em baixo os ≥ 280 µs
de que o LED precisa antes de uma mensagem. O LED interpreta a transição inicial como um bit. No
firmware original, a única mensagem é "preto" (tudo a 0), que chega como G = 0x80: **verde a meia
intensidade**, ~5–6 mA, que se mantém acordado e a dormir até ao próximo reset da alimentação. No
arranque a frio, o LED acabou de ser alimentado e a primeira mensagem chega certa, daí o primeiro
deep-sleep a 3,49 mA.

Hipóteses excluídas pelas medições:
- **Cartão SD:** sem cartão o degrau mantém-se (2,8 → 7,9 mA). O cartão custa ~0,7 mA.
- **Linha do LED a flutuar durante o deep-sleep:** prendê-la em baixo (`LED_HOLD 1`) não elimina o
  degrau e custa ~1,6 mA a mais no deep-sleep (3,49 → 5,1 mA). Com a correção, a linha fica a flutuar
  durante o deep-sleep e o repouso fica em 3,5 mA.

## Correção

Pôr o GPIO8 em baixo durante 1 ms antes de criar o canal RMT e enviar a primeira mensagem (`LED_PRELOW`
em `tools/energia/teste_deep_sleep/main/main.c`).

Para o firmware v2 com deep-sleep: o `components/status/status.c` cria o canal do LED no arranque e
envia a primeira cor a seguir. Depois de cada acordar, tem de pôr o GPIO8 em baixo ≥ 280 µs antes
desse primeiro envio. Não deve prender o GPIO8 em baixo durante o deep-sleep.

## Consequência para o RNF8

O patamar da placa em deep-sleep é **3,5 mA** em todos os ciclos, com cartão. Até ao limite de 6,03 mA
sobram ~2,5 mA de média, cerca de 150 mC por minuto para as janelas de leitura e de rádio. A média de
6,73 mA desta gravação não é a do RNF8: inclui 3 s acordado sem rádio em cada 23 s, e o cenário do
RNF8 é o firmware v2 com período de 60 s.
