# NopenEngine doğrulaması

Güncel belge şablonları, NopenScript v2, sonlu hareket ve Ev logosu için [NE-UI-007 doğrulaması](https://github.com/nopenstudio/NopenEngine/pull/14) ve [main CI kaydı](https://github.com/nopenstudio/NopenEngine/actions/runs/52615073920) geçerlidir. `make test-templates` Reçete, Sohbet, Ayarlar ve Dosyalar uygulamalarını gerçek C11 Runtime üzerinde çalıştırır. Ayrı süreçlerdeki Vulkan ve sanitizer sonuçları CI kaydında yer alır. Salt okunur paketleme, 1920×1080 QEMU ve SIPAHI-001 için [NopenOS kılavuzuna](https://github.com/nopenstudio/nopenos/blob/main/docs/nopenium/orbit.md) bakın.

## Tarihsel NE-UI-001 doğrulaması

| Kontrol | Sonuç |
| --- | --- |
| Grafik bağımlılığı olmadan yerleşim | Geçti. Panel, Stack ve Grid ölçüm ve yerleştirme, DPI değişimi ve aynı girdide sabit çizim sürümü. |
| Olaylar ve metin | Geçti. Fare basma/bırakma, klavye, odak, olay kuyruğu tavanı, Türkçe UTF-8, geçersiz UTF-8 reddi, IME ön düzenleme ve silme. |
| Handle ömrü | Geçti. Yabancı bağlam, sıfır, uydurma ve silinmiş handle'lar, ağaç döngüsü ve derinlik sınırı, 2.500 oluştur/yok et çevrimi. |
| NopenScript → Runtime → NopenUI | Geçti. NopenScript `b9e8a44` derleyicisinin ürettiği ABI 1.1 paketleri gerçek UI tıklamasından sonra temayı değiştirdi, metin kutusundaki Türkçe metni ikinci bir denetime bağladı ve tıklamalar arasında durum taşıdı. İzin reddi ve Runtime hatasından sonra uygulanmayan metin değişikliği doğrulandı. |
| Vulkan sunumu | Geçti. Mesa 25.0.7 llvmpipe, Vulkan 1.4.305 cihazı, Xvfb/SDL2 ve Khronos Validation Layer ile beş kare sunuldu. Başarılı sunum, değişiklik olmadan sabit kalan kare sayısı, 720×550 piksele yeniden boyutlandırma, 1,50 DPI ölçeği, iki yeniden açma ve normal kapanış doğrulandı. |
| Yüzey ve cihaz kaybı | Önizlemenin hata işleyicisine ayrı ayrı `VK_ERROR_SURFACE_LOST_KHR` ve `VK_ERROR_DEVICE_LOST` sonucu verilerek kaynakların bırakılması, yeniden açılması ve tekrar sunum doğrulandı. Donanımın gerçekten kaybolduğu bir senaryo bekliyor. |
| Bellek | Geçti. Grafiksiz testler, gerçek Runtime ve Vulkan smoke koşusunda ASan, UBSan ve sızıntı algılaması açıkken hata raporlanmadı. |
| Fiziksel GPU | Bekliyor. Bu Cloud makinesinde fiziksel GPU sunulmadı. CPU sürücüsünde `--hardware` ile açma denemesinin başarısız olduğu doğrulandı. |
| Yerel Nopenium sunumu | Bekliyor. Doğrulama Linux x86-64 geliştirme host'unda yapıldı. Yerel Nopenium yüzey adaptörü ve ARM64 çalışma doğrulaması açık. |

Test komutları, kurulu bağımlılıklarla depo kökünde çalıştırılır. `smoke` için etkin bir SDL görüntü oturumu veya Xvfb gerekir.

```sh
make test test-runtime NOPEN_SCRIPT=../NopenScript
VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation make smoke NOPEN_SCRIPT=../NopenScript
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 \
  make BUILD=build/sanitize SANITIZE=1 test test-runtime smoke NOPEN_SCRIPT=../NopenScript
VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation \
  make smoke NOPEN_SCRIPT=../NopenScript PREVIEW_ARGS=--hardware
```

Geçen koşuların çıktı özeti

```text
PASS headless measure/arrange, grid, stack, DPI and dirty revision
PASS headless pointer capture, keyboard, focus, backpressure, UTF-8 and IME preedit
PASS context isolation, invalid/stale handles, tree limits and 2500 create/destroy cycles
PASS NopenScript ABI 1.1: click > Runtime > NopenUI theme, UTF-8 binding, state, failure rollback and permission rejection
Vulkan device: llvmpipe (LLVM 19.1.7, 256 bits) (type 4), SDL host: x11
Vulkan smoke PASS: 5 presents, 720x550, DPI 1.50, NopenScript status 'İzmir, çığ, şüphe', light theme, injected loss recovery
```
