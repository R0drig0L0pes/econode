# ADR 0022 — LED: o provisionamento passa à frente do erro de rede

Data: 05/12/2026

Substitui a prioridade das cores definida no ADR 0010. O resto do ADR 0010 (componente `status`,
setters, listeners, tarefa `led`) mantém-se.

## Contexto
No ADR 0010 o vermelho tinha prioridade sobre o azul, e o vermelho incluía o erro de rede (servidor
inacessível após 3 tentativas). Na validação do RF3, a 05/12/2026, verificou-se que com isto o azul
quase nunca aparece:
- com credenciais Wi-Fi erradas, o cliente MQTT continua a tentar ligar-se e acumula 3 falhas antes
  das 5 falhas de autenticação que ativam o provisionamento, por isso o LED fica vermelho;
- sem cartão, o cartão em falta também dá vermelho;
- o azul só se via com o cartão presente e um `config.json` sem Wi-Fi.

O erro de rede nestes casos é consequência da falta de credenciais válidas, e o azul é o que diz ao
operador que tem de configurar o nó por BLE (RF10).

## Decisão
Nova prioridade (`pick_colour()` em `status.c`):
1. vermelho: sensor sem resposta ou cartão ausente (erros do próprio dispositivo);
2. azul: provisionamento;
3. vermelho: servidor inacessível após 3 tentativas (erro de rede);
4. amarelo: publicação em curso (impulso de 200 ms);
5. verde: normal.

## Alternativas consideradas
- Manter a ordem do ADR 0010: o estado que pede ação ao operador ficava escondido.
- Não contar falhas de transporte enquanto não há Wi-Fi: resolvia este caso, mas mexia na lógica da
  telemetria só por causa do LED.
- Uma cor nova (por exemplo, vermelho a piscar) para "rede em baixo": fora das quatro cores do RF3.

## Consequências
- Com credenciais Wi-Fi erradas, o LED passa a azul à 5.ª falha de autenticação e volta a verde quando
  o Wi-Fi e o servidor ligam.
- Um erro de sensor ou de cartão continua a dar vermelho em qualquer situação.
- O comportamento com o servidor em baixo e o Wi-Fi bom não muda (vermelho após 3 tentativas).
