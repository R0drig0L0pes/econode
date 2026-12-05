# RNF3 — tempos de resposta medidos

Tempos tirados de registos de testes no hardware, com a hora do PC em cada linha. A hora das leituras
(`ts`) vem do relógio da placa (SNTP), que difere do relógio do PC em algumas dezenas de ms.

Critério adotado para "adequado ao contexto de monitorização": com períodos de amostragem de 1 s a
3600 s, uma leitura deve chegar ao servidor e ao ecrã bem antes da leitura seguinte, e uma alteração de
configuração deve produzir efeito em poucos segundos.

| Situação | Tempo medido | Fonte |
|---|---|---|
| Aquisição → chegada ao broker (MQTT, QoS 1, rede normal) | < 0,1 s (`ts` 26–85 ms depois da hora de chegada no PC, ou seja, dentro da diferença entre relógios) | rf18-ecra-pendentes.log, seq 9504–9507 e 9517–9520 |
| Regularidade do período (5 s) com a rede em baixo | intervalos de `ts` de 5,000 s ± 1 ms durante os 46 s sem broker | rf18-ecra-pendentes.log, seq 9504–9520 |
| Broker de volta → fila esvaziada | broker arrancou às 14:47:45; placa ligada às 14:47:46; as 9 leituras pendentes entregues até 14:47:46,368 | rf18-ecra-pendentes.log e registo do broker (abaixo) |
| Ecrã: contador de pendentes | sobe um valor a cada leitura (5 s) e desaparece com a entrega | rf18-ecra-pendentes.mp4 |
| Alteração do período por MQTT (`config/set`) → eco "applied" | 0,31 s (14:38:51,738 → 14:38:52,050) | registo abaixo |
| Alteração do URI por MQTT (ws://) → ligação confirmada | ≤ 2 s (16:46:52 → 16:46:54) | rf7-config-mqtt.log |
| Notificações BLE de temperatura (período 2 s) | uma por leitura: intervalos 2,42 / 2,22 / 1,99 s | rf8-ble.txt |
| Configuração de rede sem ligação → reversão | 60 s (o valor exigido pelo RF7') | rf7-config-mqtt.log |

## Registos de 05/12/2026 usados acima

Cliente MQTT no PC (econode/1031/#), alteração do período para 5 s:

```
14:38:51.737 # published config/set {"period_s":5}
14:38:51.738 econode/1031/config/set retain=False {"period_s":5}
14:38:51.967 econode/1031/telemetry retain=False {"format_version":2,"node_id":1031,"seq":9410,...}
14:38:52.050 econode/1031/config retain=False {"config_version":1,"node_id":1031,"period_s":5,...,"last_change":{"source":"mqtt","result":"applied","detail":""}}
```

Broker (mosquitto -v), regresso depois da falha do teste do RF18:

```
14:47:45 mosquitto version 2.1.4 starting
14:47:45 Opening ipv4 listen socket on port 1884.
14:47:46 New client connected from 172.20.10.3:63011 as rf18-logger (p4, c1, k30).
14:47:46 New client connected from 172.20.10.2:62342 as econode-1031 (p4, c1, k30).
```
