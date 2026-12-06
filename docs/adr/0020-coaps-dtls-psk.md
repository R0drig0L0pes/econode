# ADR 0020 — coaps:// com DTLS 1.2 e chave pré-partilhada (PSK)

Data: 03/12/2026

Complementa os ADR 0018 e 0019. Relaciona-se com o RF15, o RF12, o RF7' e o RNF6'.

## Contexto
O RF15 exige que, com `coaps://`, a sessão seja estabelecida com DTLS e uma chave pré-partilhada
obtida do ficheiro de configuração. O RNF6' exige que a PSK não seja legível por nenhuma interface
depois de escrita. No `coap://` (ADR 0018) a placa expõe recursos sem autenticação, e por isso recusa
alterações por CoAP (PUT com 4.03). O cartão não é legível no PC do grupo, por isso a PSK também tem
de poder ser escrita sem tirar o cartão.

## Decisão
- **Onde fica a PSK:** no `config.json`, em `telemetry.psk_identity` (texto) e `telemetry.psk` (chave
  em hexadecimal, até 64 bytes, para aceitar qualquer byte). É lida no arranque e no início de cada
  sessão `coaps://`, como pede o RF15.
- **Como se escreve sem o cartão:** característica GATT `E0C0DE07` do serviço de configuração, só de
  escrita e só com ligação cifrada e autenticada (RF9'), com o formato `01`, comprimento da
  identidade, identidade, chave. A placa grava-a no `config.json`.
- **RNF6':** a PSK não tem leitura por GATT; o eco da configuração só indica `psk_configured`; a
  consola só mostra o número de bytes; o transporte apaga a cópia da chave ao parar.
- **Período de teste (RF7'):** a PSK conta como definição de rede quando o `coaps://` está em uso:
  uma PSK errada é revertida ao fim de 60 s, tal como um URI errado.
- **Sessão cliente:** DTLS 1.2 com Mbed TLS (libcoap 4.3.5), com os conjuntos PSK ativados no Mbed
  TLS (`CONFIG_MBEDTLS_PSK_MODES`, `CONFIG_MBEDTLS_KEY_EXCHANGE_PSK`). O servidor é dado como
  alcançado quando responde a um ping CoAP enviado dentro da sessão, depois do handshake. Um handshake
  falhado ou sem resultado em 30 s é repetido com uma sessão nova ao fim de 10 s; as leituras ficam
  na fila (ADR 0016).
- **Recursos da placa:** com `coaps://`, os recursos `/econode/1031/telemetry` e `/config` passam a
  existir só sobre DTLS, na porta 5684, com a mesma PSK; deixam de ser servidos em claro. Um PUT em
  `/config` vindo de uma sessão DTLS é aplicado como as alterações por MQTT (período e URI, validados
  antes de aplicar), com 2.04 se foi aplicado e 4.00 se foi recusado (o motivo vai no eco).
- **Falhas de outros pares não contam:** só as falhas da sessão cliente da placa a dão como sem
  servidor. As de um observador que saiu ou de um handshake falhado na porta da placa são ignoradas.

## Alternativas consideradas
- **Esperar pelo evento de sessão DTLS ligada:** com a libcoap 4.3.5 e o Mbed TLS, um handshake de
  cliente concluído não gera nenhum evento (`coap_session_connected` só o gera para TCP). Por isso
  verifica-se o estado da sessão. O ping dentro da sessão confirma também que do outro lado está um
  servidor CoAP, como no `coap://`.
- **PSK só no cartão:** cumpre o RF15 à letra, mas obrigava a tirar o cartão, que o PC do grupo não
  lê. A escrita por GATT continua a gravar no ficheiro de configuração, de onde a PSK é lida.
- **Certificados (DTLS com PKI):** autenticação mais forte, mas o RF15 pede PSK, e os certificados
  e as chaves privadas ocupam mais memória e tornam o handshake mais lento.
- **Manter os recursos também em claro na porta 5683:** qualquer dispositivo da rede leria a
  telemetria sem a PSK. Com `coaps://` deixam de estar disponíveis em claro.

## Consequências
- Com a PSK certa, a mudança para `coaps://` é confirmada em cerca de 2 s; com a PSK errada ou sem
  PSK, a alteração é revertida ao fim de 60 s e as leituras retidas são entregues depois.
- Com `coaps://`, a configuração pode ser alterada por CoAP, só por quem tem a PSK.
- A PSK fica em claro no `config.json` do cartão, como as credenciais Wi-Fi e a palavra-passe do
  broker (ADR 0019): ilegível por qualquer interface, mas não protegida contra quem tiver o cartão.
- Os telemóveis já emparelhados guardam a lista antiga de características; para verem a `E0C0DE07`
  é preciso esquecer o dispositivo e emparelhar de novo.
- Validado a 03/12 (docs/evidences/rf15-coaps-psk.log).
