# RNF7 — interfaces públicas e dependências entre módulos, 05/12/2026

Cada módulo é um componente ESP-IDF em `components/<módulo>/` com a interface pública em
`components/<módulo>/include/<módulo>.h`. Os cabeçalhos internos (`st7735.h`, `font5x7.h`, `dht20.h`,
`transport.h`) ficam fora de `include/` e não são visíveis aos outros módulos.

Tabela gerada a partir dos `#include` de cada módulo (ficheiros `.c` e `.h`), contando só os cabeçalhos
de outros módulos do projeto:

```
cd components
mods="board storage power config status oplog databus sensor backlight datalog display telemetry ble"
for m in $mods; do grep -hoE '#include "[a-z_]+\.h"' $m/*.c $m/include/*.h | ... ; done
```

| Camada | Módulo | Depende de |
|---|---|---|
| Plataforma | board | — |
| | storage | board, status |
| | power | board, oplog, status |
| Núcleo | config | storage |
| | status | — |
| | oplog | storage |
| | databus | — |
| Produtores | sensor | board, config, databus, status |
| | backlight | status |
| Consumidores | datalog | databus, storage |
| | display | board, config, databus, status |
| | telemetry | config, databus, oplog, status, storage |
| | ble | config, databus, oplog, power, status |

Resultado:
- Nenhum consumidor de dados (datalog, display, telemetry, ble) inclui o cabeçalho de outro consumidor.
  Em particular, o `display` não inclui `telemetry.h` nem `ble.h`: o estado da rede e do BLE que mostra
  chega-lhe pelo `status` (ADR 0010).
- As amostras chegam aos consumidores só pelo `databus` (ADR 0003); a configuração só pela interface do
  `config` (getters e listeners), sem cópias locais.
- Produtores e consumidores dependem só do núcleo e da plataforma. O `ble` usa o `power` para a
  simulação do nível de bateria (RF19); o `power` não depende do `ble`.
- Dois módulos de plataforma usam módulos do núcleo: o `storage` assinala o estado do cartão no
  `status`, e o `power` regista no `oplog` e publica o nível de bateria no `status`.
- Não há ciclos: `status` e `databus` não dependem de nenhum módulo, e o `oplog` → `storage` → `status`
  termina num módulo sem dependências.
