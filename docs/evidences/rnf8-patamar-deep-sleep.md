# Placa em deep-sleep (teste_deep_sleep)

Gerado por `tools/energia/analisar_ppk.py` a partir da gravação; não editar à mão.

| | |
|---|---|
| Gravação | `ppk2-20261204T224927.ppk2` |
| SHA-256 | `1628c0aee124c069eab417be1a50be812962853e686b382370d5f4430ed9be52` |
| Início (relógio do PC) | 2026-12-04 22:47:03 |
| Duração / amostragem | 120.00 s / 100 kS/s (12000001 amostras) |
| **Corrente média** | **17.545 mA** |
| Carga | 2.1053 C |
| Máximo | 80.6 mA |
| Patamar de repouso | 6.48 mA (percentil 5 das medianas de 10 ms) |
| Média por minuto | 17.24, 17.85 mA |

## Patamares

| Corrente (mA) | Estado provável | Tempo | Carga | Média no patamar |
|---|---|---|---|---|
| 0.0–9.5 | repouso (light-sleep) | 29.5 % | 7.0 % | 4.18 mA |
| 9.5–40 | CPU ativo, rádio desligado | 70.0 % | 91.4 % | 22.89 mA |
| 40–150 | rádio a receber | 0.5 % | 1.6 % | 56.26 mA |

## Eventos

- Picos acima de 150 mA: 0 (0.0/s), intervalo mediano nan ms.
- Receções de cerca de 2 ms a 80–100 mA (beacons Wi-Fi): 0 (0.0/s), intervalo mediano nan ms.
- Transmissões acima de 300 mA (agrupadas a 0,3 s): 0, carga total 0.0 mC (0.0 % do total).
