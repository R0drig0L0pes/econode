# Placa em deep-sleep, LIT sempre a 0

Gerado por `tools/energia/analisar_ppk.py` a partir da gravação; não editar à mão.

| | |
|---|---|
| Gravação | `ppk2-20261204T231441.ppk2` |
| SHA-256 | `2b5db24d73393139b5f12ff84ea5d9041544ca60b6cbaf3353b5dfeebdbca303` |
| Início (relógio do PC) | 2026-12-04 23:12:28 |
| Duração / amostragem | 120.00 s / 100 kS/s (12000001 amostras) |
| **Corrente média** | **10.845 mA** |
| Carga | 1.3014 C |
| Máximo | 70.0 mA |
| Patamar de repouso | 3.49 mA (percentil 5 das medianas de 10 ms) |
| Média por minuto | 9.76, 11.93 mA |

## Patamares

| Corrente (mA) | Estado provável | Tempo | Carga | Média no patamar |
|---|---|---|---|---|
| 0.0–6.5 | repouso (light-sleep) | 49.5 % | 15.0 % | 3.29 mA |
| 6.5–40 | CPU ativo, rádio desligado | 50.2 % | 83.8 % | 18.10 mA |
| 40–150 | rádio a receber | 0.3 % | 1.2 % | 47.41 mA |

## Eventos

- Picos acima de 150 mA: 0 (0.0/s), intervalo mediano nan ms.
- Receções de cerca de 2 ms a 80–100 mA (beacons Wi-Fi): 0 (0.0/s), intervalo mediano nan ms.
- Transmissões acima de 300 mA (agrupadas a 0,3 s): 0, carga total 0.0 mC (0.0 % do total).
