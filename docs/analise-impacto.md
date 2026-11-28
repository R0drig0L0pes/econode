# Análise de impacto — EcoNode v1.0 → v2.0

Grupo P3, 113811 e 112822. node_id 1031 (S = 31, D = 1, logo L = 30 % no RNF8). Mecanismo de aquisição: Message Buffer (mantém-se). Estado de partida: tag
`v1.0`. Natureza: **A** = acréscimo, **M** = modificação de interface, **R** = reescrita.

## 1. Requisitos acrescentados e alterados

| Req. | Módulos | Nat. | Alteração | Esf. |
|---|---|---|---|---|
| RF12 | telemetry, idf_component.yml | A | Transporte CoAP (`espressif/coap`) para coap:// e coaps://, em alternativa a mqtt:// e ws:// | 8 h |
| RF13 | telemetry, config | R | Interface comum de transporte escolhida pelo esquema do URI. A v1.0 já reage à mudança do URI (reinicia o cliente MQTT); passa a parar o transporte antigo, manter os pendentes na fila e reenviá-los pelo novo | 6 h |
| RF14 | telemetry | A | Mensagens CON com token, ACK, retransmissão e deteção de duplicados; nó também servidor CoAP com um recurso observável (RFC 7641) | 10 h |
| RF17 | telemetry, storage, datalog | R | Cada leitura é gravada na fila antes de qualquer envio; entrega por ordem de seq; remover o descarte acima de 256 KB da v1.0 | 8 h |
| RF5' | telemetry | M | Na v1.0 o QoS 1 já é usado, mas a mensagem conta como enviada quando `publish()` a aceita. Passa a ficar pendente até ao PUBACK (msg_id) ou ao ACK da CON | 5 h |
| RF4' | sensor, databus, datalog, storage | M | Registo com hora UTC e seq monótono que sobrevive a reinícios (hoje é `uint32_t` por arranque); estado de entrega persistente no cartão | 6 h |
| RF7' | config, telemetry, ble, storage | M | Já existem a alteração por GATT, a validação e a escrita por ficheiro temporário. Falta: o canal de telemetria como segunda origem (tópico de configuração em MQTT, recurso em CoAP), a recuperação do `.tmp` no arranque (hoje há uma janela entre `remove` e `rename`), a reversão em 60 s e o eco da configuração | 10 h |
| RF15 | telemetry, config | A | DTLS com PSK lida do config.json | 5 h |
| RF16 | telemetry, docs | A | Contagem de bytes por leitura, tempos de restabelecimento e energia por leitura (PPK2) para mqtt://, ws://, coap:// e coaps:// | 8 h |
| RF18 | status, display, telemetry | M | O TFT já mostra o backlog (`f:N`) via status; passa a contar também os enviados sem confirmação, e o número entra no JSON | 2 h |
| RF19 | power, status, ble, telemetry | A | Battery Service 0x180F e nível na telemetria. Atualizado a 26/11, após o esclarecimento do docente: sem bateria, reporta 100 %, e a simulação de outros valores é valorizada; deixa de ser preciso o divisor de tensão | 2 h |
| RF9' | ble (sdkconfig) | M | A v1.0 já usa SC, Passkey no TFT e bonds na NVS. Falta desligar o modo legacy (`CONFIG_BT_NIMBLE_SM_LEGACY`) e validar a persistência dos bonds entre reinícios | 1 h |
| RNF6' | config, ble, telemetry | M | SSID e palavra-passe já são só de escrita; a PSK também; a leitura do URI e o eco da configuração excluem segredos (incluindo utilizador e palavra-passe dentro do URI) | 2 h |
| RNF8 | power, telemetry, ble, display | R | Corrente média ≤ 30 % da v1.0 com período ≥ 60 s: deep-sleep ou rádio por janelas, retroiluminação desligada fora das janelas, perfil de consumo medido | 12 h |

Âmbito mínimo (RF12, RF13, RF14, RF17, RF5', RF4', RF7'): **53 h**. Âmbito completo: mais **32 h**.

## 2. Decisões da v1.0 invalidadas ou revistas

- **ADR 0007** (um só cliente MQTT para mqtt:// e ws://): invalidado; passa a uma interface de
  transporte com duas implementações, MQTT e CoAP.
- **ADR 0008** (backlog em ficheiro com offset, apagado no fim, limite com descarte): invalidado;
  substituído por uma fila persistente com estado por registo (pendente ou confirmado).
- **ADR 0011** (light-sleep sem deep-sleep): invalidado. Assentava em T* ≈ 34 s; com período
  ≥ 60 s o mesmo cálculo favorece o deep-sleep, e o RNF8 admite janelas de BLE e telemetria. A
  v1.0 só usa `esp_pm_configure`; as interfaces de sono do ESP-IDF 6 usadas na v2 (causas de
  despertar em mapa de bits, despertar por GPIO) ficam documentadas no novo ADR.
- **ADR 0015** (tarefas acordadas por eventos): revisto. Durante o reenvio, a telemetria acorda a
  cada 100 ms, o que a secção 5 proíbe; os pendentes passam a ser sinalizados só por task
  notification, e os dados ficam na fila.
- **ADR 0002** (Message Buffer de 224 B = 8 × (24 + 4)): revisto se o item crescer; o mecanismo
  mantém-se (secção 5) e a latência do cartão continua na fila do datalog (ADR 0003).
- **Revistos:** 0014 (o cartão passa a fila persistente obrigatória), 0004 (segunda origem,
  reversão e eco), 0009 e 0012 (só SC; a PSK como segredo).

Cada decisão invalidada dá origem a um ADR novo (0016 em diante) e o antigo passa a
"substituído por 00XX", preservando o histórico (ADR 0001).

Decisões que facilitam a adaptação: o dispatcher (0003) isola o sensor dos consumidores; o
`status` (0010) já leva ao ecrã a passkey e o backlog (RNF7); `seq` e `ts` já existem.

## 3. Conflitos e resolução proposta

1. **RF17 contra falta de cartão.** Sem cartão não há fila persistente. A v1.0 envia diretamente
   (fora de ordem) para não perder a telemetria; a v2 passa a usar uma fila limitada em RAM,
   indica a perda explicitamente (contador no JSON) e documenta o limite.
2. **RNF8 contra RF14 e RF7'.** Um nó a dormir não é servidor CoAP nem recebe configuração a
   qualquer momento. Observe e configuração remota são servidos nas janelas ativas documentadas.
3. **RF7' (reversão em 60 s) contra RNF8.** Os 60 s contam-se a partir do início da tentativa de
   ligação, com o rádio ativo até ligar ou reverter.
4. **RF13 contra RF5'.** Ao mudar de transporte, registos sem ACK são reenviados no novo e podem
   duplicar; o seq monótono permite ao servidor eliminá-los.
5. **RF7' (eco) contra RNF6'.** O eco só publica campos não sensíveis e indicadores
   (`wifi_configured`, `psk_configured`); o config.json fora do nó é uma limitação assumida.
6. **RF4' (hora UTC) contra RF17 (sem rede desde o arranque).** Antes do SNTP, os registos ficam
   com uptime, contador de arranques e `time_synced = 0`, e a hora é corrigida na sincronização;
   a entrega segue o seq.
7. **RF17 contra RNF8.** Gravar cada leitura custa energia; agrupar arrisca perdê-las numa falha de
   energia. Com período ≥ 60 s, grava-se cada leitura.
8. **RF18 ("a todo o momento") contra RNF8.** O número de pendentes é atualizado sempre no ecrã,
   mas a retroiluminação só acende nas janelas ativas ou pelo potenciómetro.

## 4. Plano e riscos

Ordem de implementação, pelas dependências: fila persistente (RF4', RF17) → confirmação de
entrega (RF5') → interface de transporte (RF13) → CoAP (RF12, RF14) → configuração em execução
(RF7') → âmbito completo. Antes de alterar a energia, mede-se a v1.0 com o PPK2 sobre a tag
`v1.0`, com período de 60 s, como referência do RNF8 e do RF16.

Riscos (hardware, 21/11): o cartão falha com o rádio ativo, provavelmente por alimentação
(RF4', RF17); com o cartão ativo no arranque do rádio, o Wi-Fi bloqueia e o BLE deixa de
responder (RNF1). Ambos são resolvidos antes da fila persistente. O RF14 pode não ser alcançável
atrás de NAT.
