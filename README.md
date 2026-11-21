# SafeMesh: Gas & Fire Early Detection System + Automated Evacuation Guidance

Proyek Akhir Praktikum IoT & Real-Time Systems 2026 - Kelompok 20

Anggota kelompok:
- Danish Al Fayyadh Sunarta (2406416951)
- Radya Gardian Pranoto (2406404592)
- Raihan Muhammad Nafis Al-Kautsar (2406413451)
- Abram Adrian Wilman Simanjuntak (2406439375)

## Introduction

Kebocoran gas dan kebakaran pada bangunan multi-ruangan seperti laboratorium, dapur bersama, atau gedung kos sering terlambat disadari karena alarm konvensional hanya berbunyi di titik sumber tanpa memberi informasi ke ruangan lain. Penggunaan satu sensor tunggal juga rawan memicu fake alert akibat asap tipis sesaat, sementara sistem IoT yang bergantung penuh pada router Wi-Fi gedung akan ikut lumpuh ketika access point utama mati. Selain itu, penghuni sering tidak mengetahui arah jalur keluar mana yang masih aman dilewati saat darurat.

SafeMesh merupakan sistem deteksi kebocoran gas dan kebakaran multi-zone secara realtime sekaligus pemandu evakuasi otomatis yang menghubungkan 4 ESP32 melalui painlessMesh network dengan dashboard Node-RED. 2 node sensor digunakan untuk memantau kadar gas/asap, api, suhu, dan panic button secara kontinu di tiap zone serta mengirimkan alert jika melewati batas. Node intermediate berperan memproses data dengan Edge Sensor Fusion sekaligus mengaktifkan kipas exhaust, servo pintu darurat, dan LED arah evakuasi menuju zona aman. Node koordinator menjadi monitoring interface dengan OLED display dan button lokal yang meneruskan data melalui MQTT ke Node-RED serta trigger notifikasi Telegram secara otomatis.

## Implementation

### Arsitektur Node & Komponen

| node | mode wifi | komponen utama | tugas utama |
| -- | -- | -- | -- |
| node sensor A & B (2x ESP32) | WIFI_STA | MQ-2, IR flame sensor, DHT11/22, panic button, buzzer, LED | baca sensor berkala, trigger ISR darurat, adaptive modem sleep (80/240 MHz), broadcast telemetry & alert ke mesh |
| node intermediate (1x ESP32) | WIFI_AP_STA | relay + kipas DC 5V, micro servo SG90, LED arah evakuasi, buzzer | jalankan Edge Sensor Fusion (SAFE, WARNING, CRITICAL), kontrol aktuator lokal & arah evakuasi, autonomous mode saat root mati |
| node koordinator / root (1x ESP32) | WIFI_AP_STA | OLED/LCD I2C, button ACK & RESET, buzzer, LED | root painlessMesh, tampilkan status zone & node health, fallback fusion saat intermediate mati, bridge MQTT 2-arah ke laptop |
| dashboard lokal (laptop) | client SoftAP root | Mosquitto broker, Node-RED Dashboard 2.0, CSV log, Telegram bot | visualisasi realtime, manual override, remote baseline calibration MQ-2, log insiden CSV, forward alert ke Telegram via USB tethering |

### Penerapan Modul Praktikum

- modul 1 & 2 (FreeRTOS & task management): pemisahan task pembacaan sensor, evaluasi darurat, display I2C, dan dedicated network task menggunakan `xTaskCreatePinnedToCore` pada Core 0 & Core 1 dengan prioritas berbeda.
- modul 3 (memory management & queue): pengiriman struct data sensor, paket mesh, dan event perintah antar-task menggunakan `xQueueCreate`, `xQueueSend`, dan `xQueueReceive` agar fungsi jaringan tidak dipanggil lintas thread secara bersamaan.
- modul 4 (deadlock & synchronization): pemakaian mutex (`xSemaphoreCreateMutex`) untuk memproteksi akses shared state zona, baseline MQ-2, flag manual override, serta bus I2C display.
- modul 5 (software timer & hardware interrupt): penggunaan `attachInterrupt` (`FromISR`) pada panic button, pin digital flame sensor, serta button ACK & RESET, ditambah FreeRTOS software timer untuk kalibrasi 5 detik, eskalasi buzzer 10 detik, dan watchdog heartbeat antar-node.
- modul 7 (Wi-Fi, MQTT, HTTP, JSON): format paket data menggunakan `ArduinoJson`, komunikasi MQTT 2-arah dengan `PubSubClient` ke broker Mosquitto lokal pada laptop, serta HTTP POST dari Node-RED ke Telegram Bot API.
- modul 8 (power management): penerapan adaptive modem sleep (`WiFi.setSleep(true)`) dan penurunan clock CPU (`setCpuFrequencyMhz(80)`) pada kedua node sensor saat kondisi aman, lalu naik otomatis ke `240 MHz` saat mendeteksi bahaya.
- modul 9 (IoT platform): pembuatan dashboard monitoring, grafik telemetri, tombol manual override, dan kalibrasi baseline MQ-2 jarak jauh menggunakan `@flowfuse/node-red-dashboard`.
- modul 10 (mesh network): komunikasi multi-node self-healing dengan `painlessMesh` beserta mekanisme dual-failover (degraded direct-to-root saat intermediate mati, dan autonomous edge control saat root mati) serta sinkronisasi state (`SYNC_REQ` / `SYNC_SNAPSHOT`) saat node menyala kembali.

### Konfigurasi Pin ESP32

| node | komponen | pin ESP32 | catatan rangkaian |
| -- | -- | -- | -- |
| sensor A & B | MQ-2 analog out (AO) | GPIO 34 (ADC1) | lewat voltage divider resistor 10 kOhm & 15 kOhm (5V ke maks 3,0V) |
| sensor A & B | IR flame digital out (DO) | GPIO 27 | hardware interrupt |
| sensor A & B | DHT11 / DHT22 data | GPIO 16 | pull-up 10 kOhm jika modul bare |
| sensor A & B | panic button | GPIO 26 | INPUT_PULLUP, hardware interrupt FALLING |
| sensor A & B | buzzer & LED hijau/merah | GPIO 25, 18, 19 | output indikator lokal zona |
| intermediate | relay kipas & PWM servo SG90 | GPIO 25, 26 | PWM servo via `ledcWrite` 50 Hz + kapasitor 470-1000 uF di jalur 5V |
| intermediate | LED arah zona A & zona B | GPIO 18, 19, 32, 33 | pasang hijau/merah per arah evakuasi |
| intermediate | LED warning & buzzer koridor | GPIO 27, 23 | output peringatan koridor |
| koordinator | OLED / LCD I2C (SDA, SCL) | GPIO 21, 22 | display status panel utama |
| koordinator | button ACK & button RESET | GPIO 26, 27 | INPUT_PULLUP, hardware interrupt FALLING terpisah |
| koordinator | buzzer panel & LED status | GPIO 25, 18, 19 | indikator alarm panel koordinator |

### Logika Fusi & Penanganan Alarm

- state `SAFE`: seluruh bacaan sensor di bawah batas aman, node sensor berjalan di mode hemat `80 MHz` + modem sleep (interval kirim 3000 ms), kipas mati, servo pada posisi 0 derajat.
- state `WARNING` (non-latched): terpicu saat selisih bacaan gas terhadap baseline (`gasDelta`) melewati ambang awal tanpa disertai api atau suhu tinggi. Kipas exhaust langsung menyala sebagai ventilasi preventif dan LED kuning aktif tanpa menutup servo pintu/katup. Status otomatis kembali ke `SAFE` jika kadar gas turun.
- state `CRITICAL` (latched): terpicu saat sensor api aktif, panic button ditekan, atau kadar gas tinggi / terkonfirmasi kenaikan suhu. Node sensor naik ke `240 MHz` (interval kirim 500 ms), kipas menyala, servo berputar 90 derajat, LED arah evakuasi menyala hijau ke arah zona yang masih aman (atau berkedip merah di kedua arah jika semua zona bahaya), log CSV tercatat, dan alert dikirim ke Telegram.
- fungsi `ACK` vs `RESET`: penekanan `BTN_ACK` atau tombol ACK di Node-RED membisukan seluruh buzzer dan menghentikan timer eskalasi 10 detik sementara kipas, servo, dan LED arah evakuasi tetap aktif. Penekanan `BTN_RESET` melepas penguncian (`latched`) serta manual override dan mengembalikan sistem ke `SAFE` apabila bacaan fisik sensor sudah aman.

## Testing and Evaluation

Rencana skenario pengujian sistem pada rangkaian fisik (data hasil pengukuran dan foto rangkaian asli akan dilengkapi setelah tahap perakitan selesai):

| skenario pengujian | parameter yang diukur | target | hasil pengujian |
| -- | -- | -- | -- |
| respons darurat lokal & mesh | latensi dari trigger panic button / sensor api hingga buzzer lokal, aktuator intermediate, dan dashboard bereaksi | < 200 ms lokal, < 500 ms antar-node | TBD |
| edge sensor fusion & kalibrasi | perilaku aktuator pada paparan asap ringan (`WARNING`) vs gas pekat/api (`CRITICAL`) setelah remote baseline calibration | tidak terjadi false critical pada asap ringan | TBD |
| dual-failover & state re-sync | waktu deteksi node mati dan keberlangsungan aktuator saat intermediate atau root dicabut lalu dipasang kembali | failover <= 6 detik, re-sync <= 2 detik | TBD |
| packet delivery rate (PDR) | persentase paket telemetri berurutan (`seq`) yang diterima root pada kondisi normal dan degraded selama 5 menit | >= 95% paket diterima | TBD |
| efisiensi mode daya (modul 8) | perbandingan frekuensi clock, interval transmisi, dan konsumsi daya node sensor pada mode ECO (80 MHz, WIFI_STA modem sleep) vs EMERGENCY (240 MHz) | penurunan daya terukur saat kondisi SAFE | TBD |

## Conclusion

Bagian kesimpulan akhir akan dilengkapi berdasarkan data empiris setelah pengujian rangkaian fisik selesai dilakukan. Secara arsitektur, SafeMesh menggabungkan penjadwalan FreeRTOS, jaringan `painlessMesh` 4-node, fusi multi-sensor di node intermediate, dan jembatan MQTT lokal ke Node-RED agar deteksi dini gas/kebakaran serta panduan arah evakuasi tetap berjalan meskipun salah satu node atau koneksi keluar mengalami gangguan.

## References

[1] Espressif Systems, "FreeRTOS Overview - ESP32 - ESP-IDF Programming Guide," Espressif Documentation, v6.1.1, 2026. [Online]. Available: https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/system/freertos.html. [Accessed: Nov. 21, 2026].
[2] Espressif Systems, "Sleep Modes - ESP32 - ESP-IDF Programming Guide," Espressif Documentation, v6.1.1, 2026. [Online]. Available: https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/system/sleep_modes.html. [Accessed: Nov. 21, 2026].
[3] painlessMesh, "painlessMesh Technical Documentation," GitLab Wiki, 2026. [Online]. Available: https://gitlab.com/painlessMesh/painlessMesh/-/wikis/home. [Accessed: Nov. 21, 2026].
[4] OASIS, "MQTT Version 3.1.1," OASIS Standard, Oct. 2014. [Online]. Available: https://docs.oasis-open.org/mqtt/mqtt/v3.1.1/os/mqtt-v3.1.1-os.html. [Accessed: Nov. 21, 2026].
