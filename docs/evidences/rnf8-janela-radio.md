# RNF8 — custo de uma janela de rádio por minuto com deep-sleep, 05/12/2026

Programa de teste `tools/energia/teste_deep_sleep` com `RADIO_WINDOW 1`; não é o firmware do EcoNode.
Mede se a placa cumpre o limite do RNF8 (0,30 × 20,10 mA = **6,03 mA**, `docs/energia.md`) com deep-sleep
e uma janela de rádio a cada 60 s.

## O que o programa faz

Em cada ciclo de 60 s:
1. Acorda e apaga o LED, com a correção do primeiro envio (`LED_PRELOW 1`, ver `rnf8-degrau-led.md`).
   Põe o ecrã em `SLPIN`.
2. Liga ao Wi-Fi e ao broker de medição `mqtt://172.20.10.3:1884` e publica uma mensagem QoS 1 em
   `econode/1031/janela`. Espera o PUBACK e desliga (`main/radio.c`).
3. Dorme em deep-sleep até completar os 60 s.

As credenciais do Wi-Fi são lidas do `config.json` do cartão no primeiro arranque e ficam na memória RTC.
Não aparecem na consola (só "SSID 17 bytes") nem são gravadas na flash (`WIFI_STORAGE_RAM`). Com
`FAST_RECONNECT 1`, a partir da segunda janela a placa liga ao BSSID e ao canal do ponto de acesso
anterior, sem procurar redes.

Montagem igual à da referência da v1.0: PPK2 em *Source meter* a 5000 mV na entrada de 5 V da placa,
jumper J5, sem USB, cartão inserido. Hotspot do telemóvel; placa 172.20.10.2, PC 172.20.10.3. Broker
`mosquitto -c mosquitto-medicao.conf -v`, com a configuração transcrita em `docs/energia.md`. Gravações de 300 s a 100 kS/s.

## Resultados

Calculados com `tools/energia/janelas_ppk.py`. Médias em janelas de 10 ms; uma janela de rádio é um troço
acima de 6 mA; a carga "acima do patamar" desconta o consumo em deep-sleep.

| | `FAST_RECONNECT 0` | `FAST_RECONNECT 1` |
|---|---|---|
| Gravação | `ppk2-20261205T163912` (início 16:34:04) | `ppk2-20261205T164815` (início 16:43:12) |
| SHA-256 | `53441fc83a856fe0ed3235b969d648e720d380b0c3bf6bafbf95b47fe9e49feb` | `086b136c61c3762c5db47cdc2dd61a6e4acc9bfb6068d784d4c14bd64cf41e88` |
| **Média em 300 s** | **6,115 mA** (acima do limite) | **4,965 mA** (18 % abaixo do limite) |
| Patamar em deep-sleep | 3,19 mA | 3,19 mA |
| Duração das janelas | 2,59 / 4,78 / 3,36 / 3,46 / 3,48 s | 2,16 / 1,98 / 2,86 / 2,94 s |
| Carga acima do patamar | 140,6 / 235,7 / 161,6 / 173,2 / 165,9 mC | 98,6 / 84,6 / 122,3 / 121,8 mC |
| Corrente média na janela | 51–58 mA | 45–49 mA |

Na gravação 2 há uma janela cortada no início (0–1,41 s) e outra no fim (299,21–300 s). As duas partes
somam o equivalente a uma janela, por isso os 300 s contêm cinco períodos de 60 s completos, tal como a
gravação 1. A média de 300 s é válida nos dois casos. A tabela só lista as janelas completas.

Verificação do orçamento: patamar + carga por janela / 60 s = 3,19 + ~110 mC / 60 s ≈ 5,0 mA, de acordo
com a média medida (4,965 mA). Para o limite de 6,03 mA, a carga por janela tem de ficar abaixo de
(6,03 − 3,19) × 60 ≈ **170 mC**.

## Verificação pelo broker

`rnf8-janela-radio-broker.log` (excerto do registo do broker; sem credenciais, o broker é anónimo): 5
mensagens em cada gravação. A hora de cada `PUBLISH`, contada a partir do início da gravação, cai no fim
de uma janela do traço. O broker regista segundos inteiros e o início da gravação vem do relógio do PC,
por isso o alinhamento é de cerca de 1 s.

| Gravação | `PUBLISH` (s desde o início) | Janelas no traço (s) |
|---|---|---|
| 1 | 52,9 / 114,9 / 172,9 / 233,9 / 293,9 | 50,40–52,99 / 110,46–115,24 / 170,46–173,82 / 230,61–234,07 / 290,67–294,15 |
| 2 | 1,3 / 60,3 / 120,3 / 181,3 / 241,3 | 0–1,41 / 58,74–60,90 / 118,88–120,86 / 179,01–181,87 / 239,17–242,11 |

## Onde se gasta o tempo

Consola, com a placa por USB antes de cada gravação (a placa não pode estar ligada ao USB durante a
medição):

```
FAST_RECONNECT 0
radio: cycle 1: fast 0, ip 2390 ms, mqtt 2434 ms, puback 2444 ms, window 2457 ms
radio: cycle 2: fast 0, ip 2720 ms, mqtt 2749 ms, puback 2758 ms, window 2771 ms
radio: cycle 3: fast 0, ip 1830 ms, mqtt 1861 ms, puback 1870 ms, window 1883 ms
FAST_RECONNECT 1
radio: cycle 1: fast 0, ip 2630 ms, mqtt 2663 ms, puback 2676 ms, window 2689 ms
radio: cycle 2: fast 1, ip 2000 ms, mqtt 2030 ms, puback 2039 ms, window 2080 ms
radio: cycle 3: fast 1, ip 2060 ms, mqtt 2090 ms, puback 2099 ms, window 2140 ms
```

Quase toda a janela é tempo até ter IP. Ligar ao broker, publicar e receber o PUBACK demora ~40 ms. Com
`FAST_RECONNECT` deixa de haver procura de redes, mas continuam a ser precisos ~2 s, o que aponta para o
DHCP do hotspot. Um IP fixo é a próxima redução possível, se for preciso mais margem.

## Conclusão

Com deep-sleep, a correção do LED e a ligação ao ponto de acesso guardado, uma janela de rádio por minuto
dá **4,965 mA**, abaixo do limite de 6,03 mA. Sobram ~1 mA de média, cerca de 60 mC por janela, para o que
esta janela ainda não inclui.

Isto ainda não valida o RNF8, porque não é o firmware v2. Falta:
- pôr no firmware v2 o deep-sleep, a correção do LED e a ligação ao ponto de acesso guardado, e juntar à
  janela a leitura do sensor e a escrita no cartão;
- medir o firmware v2 durante 300 s no cenário da referência.

Em deep-sleep o BLE não anuncia. O cenário da v1.0 tinha o BLE a anunciar, por isso esta é uma diferença
de cenário que tem de ficar registada como decisão (ADR).
