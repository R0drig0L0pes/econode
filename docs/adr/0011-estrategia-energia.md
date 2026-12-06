# ADR 0011 — Estratégia de redução de consumo: light-sleep automático, sem deep-sleep

Data: 15/11/2026

## Contexto
RF11 pede uma estratégia implementada e documentada. O nó tem de manter a interface BLE disponível e o
período de amostragem vai de 1 s a 3600 s.

## Decisão
- Gestão automática de energia (`esp_pm`): DFS 40–160 MHz e **light-sleep automático** com tickless idle.
  Todas as tarefas são orientadas a eventos, por isso o chip dorme sempre que nenhuma tem trabalho.
- `CONFIG_BT_LE_SLEEP_ENABLE` + `CONFIG_ESP_PHY_MAC_BB_PD`: o rádio BLE dorme entre eventos.
- Wi-Fi em modem sleep (`WIFI_PS_MAX_MODEM`, ver ADR 0015); anúncios BLE a 1 s (100 ms só em provisionamento).
- Retroiluminação por PWM a partir do potenciómetro, desligada abaixo de 3 %; o PWM usa o relógio
  RC_FAST para continuar durante o light-sleep. LED de estado com intensidade baixa.
- Pinos do TFT/cartão mantidos durante o sono (`gpio_sleep_sel_dis`).

## Alternativas consideradas
Deep-sleep entre amostras. Com os valores de referência do lab 7:
T* = (Q_ds − Q_ls) / (I_ls − I_ds) = (7,87 mC − 0,096 mC) / (239,2 µA − 8,3 µA) ≈ **34 s**.
Abaixo de ~34s o light-sleep gasta menos; acima, o deep-sleep compensaria. Mas o deep-sleep desliga os
rádios: perde-se a ligação BLE e a associação Wi-Fi a cada ciclo, o que contraria RF8–RF10 (o lab 7,
Questão 17 d, aponta precisamente esta consequência). Fica descartado.

## Consequências
- A consola deve usar a porta UART: a USB nativa desliga-se quando o chip dorme (lab 7).
- Pode ser desativado no `menuconfig` (EcoNode power) para comparar consumos com e sem light-sleep.
- Com o light-sleep e o tickless idle, os ticks do FreeRTOS foram medidos ~13 % mais lentos do que o tempo real; o período de amostragem é por isso marcado por um `esp_timer`, que segue o relógio real e acorda o chip.
- O RST do ecrã também tem de ser mantido durante o sono: a flutuar, o ecrã deixava de aceitar novas imagens.
