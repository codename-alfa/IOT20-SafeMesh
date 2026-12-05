# Leaf 1 (Zona A)
Bagian ini merupakan Leaf Node yang melakukan pembacaan sensor-sensor untuk mendeteksi bahaya dari dalam lab dan memberitahukan adanya bahaya menuju node core (Koordinator).

## Komponen yang digunakan

| Nama | Pin | Keterangan |
| -------- | -------- | -------- |
| DHT 11 | Data - GPIO 16 | Mengukur suhu dan kelembapan ruangan |
| MQ-2 | Analog Out - GPIO 34 | Mendeteksi adanya gas |
| KY-026 | Digital Out - GPIO 27 | Mendeteksi api di dalam ruangan dan memberikan hardware interrupt ketika terdeteksi |
| Push Button | Pin - GPIO 26 | Mambuat hardware interrupt manual jika melihat potensi bahaya yang tidak terdeteksi oleh sensor |
| Buzzer | Input - GPIO 25 | Memberikan peringatan melalui alarm jika terdeteksi bahaya |
| LED | Input - GPIO 18 & 19 | Indikasi status keadaan saat ini hijau berarti aman, sedangkan merah berarti terdeteksi bahaya |

## Diagram
![image](https://hackmd.io/_uploads/S1YkL9jyXe.png)