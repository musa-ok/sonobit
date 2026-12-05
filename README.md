# amodem — Ses Dalgalarıyla Güvenilir Veri Aktarımı

Veri Haberleşmesi dersi projesi. İki bilgisayar arasında **yalnızca hoparlör ve mikrofon** kullanarak
dosya/mesaj aktaran, tamamen C ile yazılmış bir akustik modem.

| Katman     | Yöntem                                                                 | Dosya        |
|------------|------------------------------------------------------------------------|--------------|
| Uygulama   | `send` / `recv` / `encode` / `decode` / `bench`                        | `src/main.c` |
| ARQ        | Durdur-ve-Bekle: START + DATA + ACK, sıra no, zaman aşımı              | `src/arq.c`  |
| Çerçeve    | başlık (tip, bayrak, sıra, uzunluk) + CRC-8, yük + CRC-32             | `src/frame.c`, `src/crc.c` |
| FEC        | genişletilmiş Hamming(8,4) SECDED + 8×8 bit serpiştirici              | `src/fec.c`  |
| Fiziksel   | sürekli fazlı M-FSK (M = 2/4/16), Goertzel, 8 fazlı sembol senkronu   | `src/modem.c`|
| Donanım    | PortAudio (yarı çift yönlü, kendi sesini susturur), WAV               | `src/audio.c`, `src/wav.c` |
| Benzetim   | AWGN, darbe gürültüsü, yankı; BER / FER / ARQ deneyleri               | `src/channel.c`, `src/bench.c` |

## Derleme

```sh
brew install portaudio        # bir kez
make                          # build/amodem
make test                     # 219 birim + uçtan uca test
make NOAUDIO=1                # ses kartı olmadan (yalnızca WAV ve benzetim)
```

## Kullanım

**İki bilgisayar arasında canlı aktarım** (sesi açın, cihazlar 0,5–1 m arayla):

```sh
# Alıcı bilgisayar
./build/amodem recv -o ~/Desktop

# Gönderen bilgisayar
./build/amodem send -m "Merhaba hocam!"
./build/amodem send -i resim.png
```

macOS ilk çalıştırmada Terminal/VS Code için mikrofon izni ister; izin verin.
Aynı bilgisayarda iki terminalde de denenebilir.

**Ses kartı olmadan, WAV dosyasıyla:**

```sh
./build/amodem encode -i notlar.txt -o yayin.wav             # dosyayı sese çevir
./build/amodem encode -m "test" -o gurultulu.wav --esn0 11   # 11 dB gürültü ekleyerek
./build/amodem decode -i yayin.wav -o cikti/                 # sesten dosyayı geri çıkar
```

`yayin.wav` telefonla çalınıp başka bir cihazda kaydedilirse, kayıt da `decode` ile çözülebilir
(44,1 kHz / 48 kHz, 16/24/32 bit WAV desteklenir).

**Ayarlar** (iki tarafta aynı olmalı): `-M 16` (16-FSK, 4 bit/sembol), `-b 50` (daha yavaş, daha sağlam),
`--nofec`, `-f 1500 -s 200` (ton frekansları), `-g 0.25` (yankılı odalar için koruma aralığı),
`-v 0.8` (ses seviyesi).

## Deneyler

```sh
make results     # results/ber.csv, fer.csv, arq.csv
```

* `bench ber`: Eb/N0'a karşı bit hata oranı (M = 2, 4, 16), benzetim ve kuramsal uyumsuz M-FSK eğrisi
* `bench fer`: AWGN ve darbe gürültüsü altında, FEC açık/kapalı çerçeve hata oranı
* `bench arq`: 256 baytlık dosyanın ARQ ile aktarımında net hız ve yeniden iletim sayısı
* `bench echo`: tek yansımalı yankıda gecikmeye göre çerçeve hata oranı (koruma aralığı 0 / 0,25)

Ön sonuçlar (4-FSK, 100 baud):

* Benzetim BER'i kuramla örtüşüyor.
* FEC yaklaşık 2 dB kazanç sağlıyor. Darbe gürültüsünde FEC yokken FER %2–3'te takılıyor, FEC ile 0'a iniyor.
* Es/N0 < 10 dB'de aktarımı yalnızca FEC açıkken tamamlayabiliyoruz. Temiz kanalda ise FEC kapalıyken
  net hız daha yüksek: 63 bit/s'e karşı 44 bit/s.
* Hiçbir koşulda sezilemeyen (CRC'den kaçan) hata görülmedi.

## Öneri raporu

Hocanın şablonuyla (`report_template.zip`) hazırlanan teslim sürümü: `docs/sablon/240309005_OK.tex`
(TikZ diyagramları, `docs/sablon/data/*.csv`'den çizilen grafikler). `docs/oneri/` eski taslaktır.

```sh
make oneri       # 240309005_OK.pdf  (tectonic gerekir: brew install tectonic)
```

## Final teslimi

`final/teslim/240309005_OK.zip`: rapor (`docs/final/rapor.tex`, 5 sayfa), `NASIL_CALISTIRILIR.txt`,
`veri_numunesi.wav`, `Makefile`, `src/`, `tests/`.
