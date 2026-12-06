# Painel de visualização em tempo real (demonstração)

O enunciado pede, na secção "Demonstração", um setup que permita visualizar em tempo real as
medidas publicadas, com software open source. Esta pasta tem um painel pronto em
**Node-RED** com o **Dashboard 2.0** (`@flowfuse/node-red-dashboard`). Os dois são open source
(Apache 2.0). Não é preciso programar nada: basta importar o ficheiro e apontar para o broker.

Ficheiros:
- `painel-econode.json`: o fluxo para importar no Node-RED.
- `exemplo-dados-de-teste.png`: o painel a funcionar com **dados de teste** (não são da placa).
  Foi testado com um broker local e mensagens iguais às das evidências. Não serve como evidência.

## O que o painel mostra

Lê os tópicos que o firmware já publica (`econode/1031/...`). Não é preciso mudar o firmware.
Só funciona com a placa em mqtt://, mqtts:// ou ws://: com coap:// ou coaps:// as leituras vão para o
servidor CoAP e não passam pelo broker, e o painel fica sem dados.

| Tópico | No painel |
|---|---|
| `telemetry` | gráficos da temperatura e da humidade (última hora); última leitura e `seq`; pendentes (RF18); perdidas; bateria (RF19) |
| `status` | ligação: `online` / `offline` (Last Will) |
| `config` | eco da configuração: período, esquema do URI, se está em teste; última alteração (origem e resultado, RF7') |

Com a hora sincronizada (`synced`: 1), os gráficos usam a hora da leitura (`ts`). Assim, as leituras
que chegam atrasadas da fila do cartão ficam no sítio certo. Sem sincronização, usam a hora de
chegada.

## Instalar (uma vez, no PC)

1. Instalar o Node.js (versão LTS).
2. Instalar e arrancar o Node-RED:
   ```
   npm install -g --unsafe-perm node-red
   node-red
   ```
3. Abrir o editor em http://localhost:1880.
4. Menu ☰ → **Manage palette** → **Install** → procurar `@flowfuse/node-red-dashboard` → Install.

## Importar o painel

1. Menu ☰ → **Import** → **select a file to import** → `painel-econode.json` → **Import**.
2. Carregar em **Deploy** (canto superior direito).
3. Abrir o painel em http://localhost:1880/dashboard.

Por omissão, o painel liga-se ao broker público `test.mosquitto.org:1883`, o mesmo do
`config.json` do cartão. Se a placa estiver a publicar aí, os dados aparecem logo.

## Ligar ao broker local com TLS (ADR 0019)

Fazer isto quando a placa estiver no Mosquitto do PC (`mqtts://...:8883`):

1. No editor, fazer duplo clique num nó roxo **mqtt in** → lápis ao lado de **Server**
   ("Broker EcoNode").
2. Separador **Connection**:
   - **Server**: `127.0.0.1` (o painel corre no mesmo PC que o broker); **Port**: `8883`. O certificado
     do broker (`tools/mosquitto/certificado-servidor.sh`) tem `IP:127.0.0.1` e os IP do PC no
     subjectAltName, mas não o nome `localhost`: com `localhost` a verificação do certificado falha.
   - Marcar **Use TLS** → lápis ao lado de **TLS Configuration** → em **CA Certificate**,
     carregar o `ca.pem` da CA própria (o mesmo de `tools/mosquitto/`). Manter **Verify server
     certificate** marcado.
3. Separador **Security**: **Username** `operador` e a palavra-passe dele. O `operador` é o
   utilizador que pode ler todo o `econode/1031/#`; a palavra-passe da placa (`econode-1031`) não
   serve, porque essa só pode ler `config/set`.
4. **Update** → **Done** → **Deploy**. Debaixo dos nós **mqtt in** deve aparecer "connected".

## Mudar a configuração durante a demonstração (RF7')

O painel só mostra dados, não envia nada. Para mudar o período ou o URI pelo canal de telemetria,
basta publicar em `config/set` com o `mosquitto_pub`, que vem com o Mosquitto. O eco aparece no
painel, em "Configuração" e "Última alteração".

Broker local (só o `operador` pode publicar aqui):
```
mosquitto_pub -h <IP do PC> -p 8883 --cafile ca.pem -u operador -P '<palavra-passe>' \
  -t econode/1031/config/set -m '{"period_s": 5}'
```

Broker público:
```
mosquitto_pub -h test.mosquitto.org -t econode/1031/config/set -m '{"period_s": 5}'
```

Também dá para publicar a partir do próprio Node-RED: um nó **inject** ligado a um nó
**mqtt out**.

## Para a demonstração

- O broker e o Node-RED têm de estar a correr no PC, com o PC no hotspot (ADR 0019).
- Para a parte BLE, o enunciado pede uma app genérica: nRF Connect ou LightBlue no telemóvel.
- Vale a pena tirar uma captura do painel com a placa real e guardá-la como evidência, por
  exemplo em `docs/evidences/`.
