# ADR 0004 — Modelo de acesso à configuração

Data: 15/11/2026

## Contexto
A configuração vem de `/sdcard/config.json` (RF7, RNF5) e pode ser alterada em funcionamento por BLE (RF9, RF10). O enunciado proíbe que os módulos copiem valores de configuração para variáveis locais no arranque. As credenciais não podem aparecer no ecrã nem no log (RNF6).

## Decisão
- O módulo `config` é a única fonte de verdade. Expõe *getters* tipados, protegidos por mutex; os
  módulos chamam-nos sempre que precisam de um valor.
- Os *setters* validam, aplicam em memória e notificam *listeners* registados (`config_add_listener()`),
  para que a alteração tenha efeito imediato (p. ex. a tarefa de aquisição é acordada quando o período
  muda).
- `config_persist()` escreve primeiro num ficheiro temporário e só depois o renomeia, para que uma falha de
  energia não deixe um ficheiro meio escrito.
- Ficheiro inexistente ou inválido: usam-se valores por omissão compilados e o erro é sinalizado;
  campos inválidos individuais são rejeitados e mantém-se o valor por omissão.
- O ficheiro inclui `config_version`; o firmware avisa se a versão não for a esperada.
- O módulo nunca regista a palavra-passe; `config_get_wifi_password()` está documentada como segredo.

## Alternativas consideradas
- Estrutura global lida no arranque: viola a regra do enunciado e impede alterações em funcionamento.
- NVS em vez do cartão: o enunciado exige o ficheiro JSON no cartão. Pode ser reconsiderado para as
  credenciais (NVS cifrada), ficando registado num ADR futuro.

## Consequências
- Cada leitura tem o custo de tomar um mutex, desprezável face aos períodos envolvidos.
- Pendente: a palavra-passe fica em texto claro no cartão. A discutir no ADR de segurança.
