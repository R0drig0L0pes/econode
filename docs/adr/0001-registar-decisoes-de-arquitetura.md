# ADR 0001 — Registar decisões de arquitetura

Data: 15/11/2026

## Contexto
O enunciado exige que todas as decisões estruturais fiquem documentadas em `docs/adr/`, com as
alternativas consideradas. O cliente pode rever a especificação durante o desenvolvimento, pelo que é
necessário saber, para cada decisão, porque foi tomada e o que a invalidaria.

## Decisão
Cada decisão é registada num ficheiro `NNNN-titulo.md` com as secções: Contexto, Decisão,
Alternativas consideradas, Consequências. Um ADR aceite não é reescrito; se a decisão mudar, cria-se
um novo ADR que o substitui e indica qual o ADR anterior.

## Alternativas consideradas
- Documentar as decisões apenas no relatório final: perde-se o raciocínio do momento.
- Wiki do GitHub: fica fora do histórico do repositório.

## Consequências
O histórico de decisões é verificável no `git log` e pode ser referido no registo de progresso semanal.
