# Прошивка Ancient Pulse для ESP32-C3

Образы рассчитаны на ESP32-C3 с 4 МБ Flash и TFT-дисплеем ST7789 320×240. Подключение дисплея описано в README репозитория.

## Первичная установка по USB

Закройте Ancient Pulse через меню в трее, чтобы освободить COM-порт. Запишите полный образ командой esptool, заменив `COM4` на порт платы.

```powershell
python -m esptool --chip esp32c3 --port COM4 write-flash 0x0 AncientPulse-ESP32-C3-Full.bin
```

## Обновление установленной прошивки

На вкладке **Device** выберите `AncientPulse-ESP32-C3-OTA.bin` в разделе обновления прошивки. После записи устройство перезапустится.
