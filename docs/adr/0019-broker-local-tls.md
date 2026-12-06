# ADR 0019 — Broker local com TLS, autenticação e permissões por tópico

Data: 03/12/2026

Complementa os ADR 0017 e 0018. Relaciona-se com o RF7' e o RNF6'.

## Contexto
O RF7' permite alterar o período e o URI pelo canal de telemetria (tópico `econode/1031/config/set`).
No broker público test.mosquitto.org, qualquer cliente pode publicar nesse tópico e ler a telemetria,
e a placa não verifica a identidade do broker. Para o canal de configuração ser aceitável, o broker
tem de autenticar os clientes, limitar o que cada um pode publicar e ler, e a placa tem de verificar
que fala com o broker certo. A placa usa o hotspot de um telemóvel, que também liga o PC.

## Decisão
- **Broker:** Mosquitto 2.1 no PC, só com um listener MQTT sobre TLS 1.2 na porta 8883; sem
  clientes anónimos. Configuração em `tools/mosquitto/` (não entregue: tem as chaves e as
  palavras-passe).
- **Certificados:** CA própria (ECDSA P-256, 2 anos) que assina o certificado do broker. O
  certificado do broker tem os IP do PC no subjectAltName e é reemitido quando o IP muda
  (`certificado-servidor.sh`); a CA não muda, por isso a placa não precisa de ser alterada.
- **Utilizadores e permissões:** `econode-1031` (a placa) só pode publicar em `telemetry`, `status` e
  `config` e só pode ler `config/set`; `operador` (painel e scripts de teste) pode ler todo o
  `econode/1031/#` e é o único que pode publicar em `config/set`. Cada utilizador tem uma
  palavra-passe aleatória de 20 caracteres.
- **Credenciais na placa:** dentro do URI (`mqtts://econode-1031:<palavra-passe>@<ip>:8883`), escrito
  por GATT com ligação cifrada e autenticada (RF9'). A leitura do URI por GATT devolve
  `mqtts://***@<ip>:8883` (RNF6').
- **Verificação do broker pela placa, por ordem:** `ca.pem` na raiz do cartão, se existir; senão,
  para um endereço privado (RFC 1918), a CA local compilada no firmware
  (`components/telemetry/certs/ca_local.pem`); senão, o conjunto de CA públicas do ESP-IDF.

## Alternativas consideradas
- **Só o `ca.pem` no cartão:** era a ideia inicial, mas exige tirar o cartão da placa e um leitor no
  PC. O certificado da CA não é secreto, por isso compilá-lo no firmware não reduz a segurança; o
  cartão continua a ter prioridade, para trocar a CA sem recompilar.
- **CA local sempre que não há `ca.pem`:** os brokers públicos com `mqtts://` deixariam de ser
  aceites, porque o certificado deles é assinado por uma CA pública. Por isso a CA local só é usada
  para endereços privados.
- **Certificado de cliente (TLS mútuo) em vez de palavra-passe:** autentica melhor a placa, mas a
  chave privada teria de ir para o cartão ou para o firmware, e o GATT não tem uma característica
  para a escrever. Fica como melhoria possível.
- **Broker público com credenciais (porto 1884 do test.mosquitto.org):** as credenciais desse porto
  são públicas e partilhadas por todos; serviu só para testar o RNF6'.

## Consequências
- Sem as credenciais do `operador`, ninguém na rede altera a configuração nem lê a telemetria; a
  placa recusa um broker cujo certificado não seja assinado pela CA local.
- A palavra-passe da placa fica em claro no `config.json` do cartão, dentro do URI. Não é legível por
  nenhuma interface (RNF6'), mas é legível por quem tiver o cartão na mão.
- Com uma palavra-passe errada ou o broker parado, a mudança de URI é revertida ao fim de 60 s
  (RF7').
- O broker tem de estar a correr no PC, com o PC no hotspot, para a demonstração.
