# NE-UI-004 · Nopenium Yörünge

Bu belge Yörünge’nin NE-UI-004 mimarisini kaydeder. Güncel eşlenik sürümler ve QEMU komutları [NopenOS kılavuzunda](https://github.com/nopenstudio/nopenos/blob/main/docs/nopenium/orbit.md) yer alır. NopenEngine tabanı NE-UI-003 (`e529dcc4f646ed2beb9d9560d0f162381c21c9e8`). NopenOS tabanı yerel NPI v1 (`4ff22f8078a7a36fd77c9e6f5841cd3975e24a7d`).

## Derleme ve doğrulama

NopenOS'ta `make nopenium`, NopenEngine'de aşağıdaki komutlar çalıştırılır. Bağımlılıklar C11 derleyicisi, Vulkan yükleyici ve sürücü, glslang, FreeType, DejaVu Sans, Python ve NopenScript Runtime/derleyicisidir.

```sh
make NOPEN_OS=../NopenOS NOPEN_SCRIPT=../NopenScript orbit
NOPENIUM_ORBIT_FONT=/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf \
  make NOPEN_OS=../NopenOS NOPEN_SCRIPT=../NopenScript test-orbit
```

Doğrulama çalıştırıcısı canlı Vulkan tamponlarını üretir ve `build/orbit-captures` dizinine PPM kaydeder. Khronos katmanını `VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation` ile, lavapipe ICD dosyasını `VK_DRIVER_FILES` ile seçin. ASan ve UBSan için ayrı bir `BUILD` diziniyle `SANITIZE=1` ekleyin. NopenOS'un `stage-nopenium.py --orbit-engine` seçeneği ve `nopenium=orbit` çekirdek parametresi DRM/KMS oturumunu açar.

## Kullanım

- Kokpitte `Nopenium` veya `F1` yerel sahneleri açar. İçerikte `Super` veya `F1` Yörünge'yi gösterir. `Super+Q/E` sahne seçer ve `Super` bırakılınca sahneye girer. `Super+Shift+Q/E` komşuyu böler.
- Kartı başka kartın kenarına sürükleyerek iki sahneyi birleştirin. Kartın merkezine sürüklemek sırasını değiştirir. Bölücü %30–%70 arası ayarlanabilir. Yörünge'de bölünmüş sahnenin bir parçasını yatay yönde boşluğa çıkararak ayırın.
- Kartı aşağı çekmek süreci dondurur. Kartı tıklamak süreci uyandırır. Yukarı çekmek veya orta tıklamak kapatır. Görev Yöneticisi'nde kapalı uygulama adına tıklamak yeniden başlatır.
- NopenShell girişi `ortam durum`, `dondur`, `uyandır` ve `kapat` komutlarını seçili sahne için uygular. Komutlar sabit bir tabloya bağlıdır ve sistem kabuğu çalıştırmaz.

## Kaynak sahipliği

Kabuk, sabit beş sahne uygulamasını başlatan kısıtlı bir NPI istemcisidir. Her uygulama kendi Vulkan cihazı ve NopenUI bağlamında çalışır. Her kare boyutu ve mühürleri kontrol edilen, salt okunur eşlenen bir XRGB tamponudur. NopenScript yalnızca `launch.app` içindeki NopenUI bağını görür. KMS ve evdev aygıtları kabukta ve çocuklarda kapalıdır. Uygulama süreci ve Vulkan sahnesi yalnızca onu başlatan kabuk tarafından yönetilir.

İçerik Vulkan SDF ile çizilir. Yörünge CPU üzerinde izdüşüm yapar, istemci tamponlarını örnekler ve sağlanan tasarım referansından uyarlanan şeffaf işaretçiyi ekler. DRM/KMS kopya yolunda sayfa değişimi tamamlandığında bir sonraki sunuma izin verilir. DMA-BUF aktarımı ve fiziksel GPU performansı bu doğrulamanın dışındadır. Kokpit ve Görev Yöneticisi ölçümleri en fazla saniyede bir yenilenir. Yeni ölçüm değişmediyse animasyon, girdi veya istemci güncellemesi dışında kare üretilmez.

Delege edilmiş bir cgroup v2 dizini `NOPENIUM_ORBIT_CGROUP` ile verilirse Magma onu kullanabilir. Standart QEMU imajında çocuk süreçlere `SIGSTOP` / `SIGCONT` ve `sched_setaffinity` uygulanır. Ses eylemi, ses arka ucu olmayan sistemlerde pasif görünür. Sıcaklık ve GPU kullanımı sürücüden okunabildiğinde gösterilir. Android ve Windows adaptörleri kapalı durumdadır ve 0 MB gösterir.
