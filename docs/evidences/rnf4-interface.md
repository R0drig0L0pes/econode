# RNF4 — interface simples e intuitiva, 05/12/2026

O nó tem quatro pontos de contacto com o utilizador: o ecrã TFT, o LED RGB, o potenciómetro e a
interface BLE. Para cada um, a tabela indica o que o utilizador vê ou faz, onde isso está no código e que
gravação já o mostra a funcionar.

## Ecrã TFT (`components/display/display.c`)

| Ecrã | O que mostra | Código | Gravação |
|---|---|---|---|
| Arranque | "EcoNode", node_id, base dos tópicos e UUID do serviço GATT: o que é preciso para configurar o MQTTX e o nRF Connect, sem consultar documentação | `draw_boot`, linha 102 | `rnf4-ecra-arranque.jpg` |
| Principal | Temperatura em letra grande (escala 3) e humidade (escala 2), com unidades. Sem leitura válida: "--.-°C" a vermelho e o motivo ("a aguardar leitura" ou "erro no sensor") | `draw_main`, linha 183 | `rf18-ecra-pendentes.mp4` |
| Cabeçalho | Nome do nó, hora (só depois de sincronizada) e "f:N" a amarelo, com N mensagens em espera, quando há backlog | `draw_header`, linha 164 | `rf18-ecra-pendentes.mp4`, `rf18-ecra-pendentes.log` |
| Barra de estado | `NET:OK/WIFI/.../OFF/ERRO`, `BLE:ADV/LIG/SEG/OFF`, `SD:OK/--`. Verde para "tudo bem", amarelo para "em curso", vermelho para "erro" | `draw_status_bar`, linha 152 | `rf18-ecra-pendentes.mp4` |
| Provisionamento | "PROVISIONAMENTO" a azul, "Sem rede configurada." e o nome BLE a que o utilizador se deve ligar. Durante o emparelhamento: "Codigo BLE:" e o código de 6 dígitos em letra grande | `draw_provisioning`, linha 201 | `rnf4-ecra-provisionamento.jpg` (com `NET:ERRO BLE:ADV SD:OK` e o LED azul); código BLE: sem fotografia (ver o teste abaixo) |

As etiquetas da barra têm no máximo 4 letras, para caberem em 160 px sem cortes (comentário antes de
`net_label`, linha 129). O ecrã de arranque tem uma etiqueta em inglês, "GATT service UUID:"; as
restantes mensagens estão em português.

## LED RGB (`components/status/status.c`)

Uma cor de cada vez, por ordem de prioridade (`pick_colour`, linha 35; ADR 0022):

| Cor | Significado | O que o utilizador deve fazer |
|---|---|---|
| Vermelho | Sensor ou cartão em falha, ou rede em erro depois de 3 tentativas | Verificar a ligação indicada na barra de estado (`NET:ERRO` ou `SD:--`) |
| Azul | Provisionamento | Ligar por BLE ao nome mostrado no ecrã |
| Amarelo (impulso) | Envio de uma leitura | Nada |
| Verde | Tudo bem | Nada |

O LED e a barra de estado mostram a mesma informação: o LED vê-se de longe, e o ecrã diz qual é a falha.
Gravação: `rf3-led-estado.mp4` (verde, amarelo a cada envio, vermelho com o broker parado) e
`rf3-led-estado.log` (azul).

## Potenciómetro

Uma só função, regular o brilho do ecrã. No fim do curso o ecrã apaga-se, para poupar energia
(`components/backlight/`). Gravação: `rf6-potenciometro.mp4`.

## Interface BLE (`components/ble/ble.c`)

- Nome anunciado `EcoNode-1031`, igual ao que o ecrã de provisionamento mostra.
- O código de emparelhamento aparece no TFT, sem ser preciso abrir a consola.
- Os valores têm todos o mesmo formato, `[versão=01][valor]`: por exemplo, o período de 10 s escreve-se
  `01 0A 00` e o URI é `01` seguido do texto em UTF-8.
- Um valor inválido é recusado com um erro ATT normalizado (`BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN`,
  `BLE_ATT_ERR_VALUE_NOT_ALLOWED`), que o nRF Connect mostra: comprimento errado dá
  *Invalid Attribute Value Length*, um valor fora do intervalo dá *Value Not Allowed* e a escrita sem
  emparelhamento dá *Insufficient Authentication*.
- A característica de estado (`E0C0DE06`) envia notificações, e o utilizador vê passar a rede a 3 (ligado
  ao broker) quando termina o provisionamento.
- Gravações: `rf8-ble.txt` (serviços, leituras e notificações sem emparelhamento) e `rf9-rf10-consola.log`.

## Fotografias dos ecrãs

| Ficheiro | Ecrã | Como obter |
|---|---|---|
| `rnf4-ecra-arranque.jpg` | arranque: node_id, tópicos, UUID GATT | carregar no botão RST e fotografar nos 4 s seguintes (`BOOT_SCREEN_MS`) |
| `rnf4-ecra-provisionamento.jpg` | "PROVISIONAMENTO", "Sem rede configurada.", nome BLE | mudar a palavra-passe do hotspot; ao fim de 5 falhas de autenticação a placa entra em provisionamento; repor a palavra-passe no fim |
| (não obtida) | "Codigo BLE:" e o código de 6 dígitos | não foi possível fotografar; o emparelhamento com o código do ecrã foi testado 10 vezes (abaixo) |

## Teste com um utilizador

Participante: colega que nunca usou o EcoNode. Recebe só o enunciado de cada tarefa, sem explicações nem
este documento; quem conduz não ajuda, a não ser que o participante desista (conta como "com ajuda").
Cronometrado do fim da leitura do enunciado até à resposta ou ação.

| # | Tarefa (enunciado dado ao participante) | Critério de sucesso | Tempo | Sem ajuda? | Comentário do participante |
|---|---|---|---|---|---|
| 1 | "Qual é a temperatura e a humidade agora?" | lê os dois valores do ecrã principal, com unidades | | | |
| 2 | "O nó está a enviar dados para o servidor?" | responde sim, pelo `NET:OK` ou pelo LED verde | | | |
| 3 | Desligar o hotspot e esperar que o ecrã mostre `f:1` (até ~1 min com período de 60 s). "E agora? Há leituras por enviar?" | responde não ligado (`NET:ERRO`/LED vermelho) e lê o `f:N` | | | |
| 4 | "Deixa o ecrã mais escuro." | roda o potenciómetro | | | |
| 5 | "Liga-te ao nó com esta aplicação (nRF Connect) e emparelha." | encontra `EcoNode-1031` e introduz o código mostrado no ecrã | | | |

Critério do RNF4: as cinco tarefas feitas sem ajuda, as tarefas 1 a 4 em menos de 30 s cada e a tarefa 5
em menos de 3 min.

Resultado, registado pelo grupo a 05/12/2026: as cinco tarefas foram feitas sem ajuda e dentro dos tempos
do critério. Os tempos de cada tarefa e os comentários do participante não foram registados, por isso a
tabela acima não tem valores. O emparelhamento com o código mostrado no ecrã (tarefa 5) foi repetido 10
vezes, sempre com o mesmo resultado.

## Limites desta evidência

As secções sobre o ecrã, o LED, o potenciómetro e o BLE vêm da inspeção do código e das gravações dos
outros requisitos: mostram que cada estado do nó tem uma indicação visível e que cada ação tem uma
resposta. Se a interface é intuitiva para quem não a conhece mede-se no teste com um utilizador acima.
