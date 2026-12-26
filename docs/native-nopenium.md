# NE-UI-002 · NopenEngine yerel istemcisi

`ui-native` dalı NE-UI-001 PR #1’in `54c5cf0999e7c024855b531c67b5dbefd5119bb9` ucundan türedi. Önceki SDL2 önizlemesi ve sürümlü C Runtime köprüsü aynı giriş noktalarını kullanır. Yerel örnek, NopenOS tarafındaki NPI istemci arşivine bağlanır. [NopenOS kaynakları ve derleme](https://github.com/nopenstudio/nopenos/blob/nopenium-native/docs/nopenium/preview.md)

| Alan | Değişiklik |
| --- | --- |
| `ui/src/vulkan.c`, `ui/include/nopenui/vulkan.h` | Mevcut pipeline, shader ve geometrinin Vulkan 1.0 offscreen hedefi. Fence ve transfer bariyeriyle CPU okunabilir BGRA8 çıktı. Vulkan WSI veya sunum uzantısı gerektirmez. |
| `ui/src/{ui,input,layout}.c`, `ui/include/nopenui/ui.h` | Mantıksal genişliğe göre AUTO/PC/Tablet/Phone politikası, sabit kontrol kimliklerine ek UTF-8 erişilebilir etiket, seçim, tıkla ve sürükle imleci, klavyeyle seçim, seçimin üzerine yazma ve IME preedit görünümü. ABI 1 ek girişleri eski çizim yapısını korur. |
| `examples/nopenium/desktop.c` | SDL’siz kabuk ve ayrı Notlar istemcisi. Konuk girişi, kesirli DPI, Vulkan kareleri, alındı onayı ve NopenScript tema/metin bağlama. |
| `examples/preview/canvas.c`, `examples/preview/main.c` | Ortak FreeType çiziminde seçim görünümü ve SDL host’ta Ctrl+A. |
| `tests/ui.c`, `tests/readback.c` | Unicode seçim ve preedit, görünüm politikası ve gerçek Vulkan piksel/yeniden boyutlandırma regresyonları. |

`nui_viewport` için mantıksal genişlik 840 DIP ve üstünde PC, 540–839 DIP arasında Tablet ve daha dar alanda Phone politikası önerilir. Açık politika tercihi ve kesirli DPI birbirinden bağımsızdır. Metadata sorguları kontrol kimliğiyle yapılır. İşletim sistemi erişilebilirlik ağacı, ekran okuyucu adaptörü ve erişilebilir eylem protokolü daha sonraki kapsamdadır.

Yerel giriş Türkçe Q veya US XKB düzeni ve isteğe bağlı Compose tablosunu kullanır. SDL host, sistem IME’sinden kesinleşen metni ve ön düzenleme olayını iletir. C11 seçim ve silme şu anda Unicode skalerlerine göre çalışır. Birleşik grapheme kümeleri ve iki yönlü metin için utf8proc veya ICU, biçimlendirme için HarfBuzz ve yön çözümü için FriBidi uygun adaylardır. FreeType bu sürümde ölçüm ve rasterizasyon yapar. HarfBuzz, FriBidi, sistem çapında IME ve ekran okuyucu entegrasyonu açık kalır.

```sh
make test test-runtime NOPEN_SCRIPT=../NopenScript
VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation make test-readback
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 \
  VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation \
  make BUILD=build/sanitize SANITIZE=1 test test-runtime test-readback smoke NOPEN_SCRIPT=../NopenScript
make BUILD=build/native native NOPEN_OS=../NopenOS NOPEN_SCRIPT=../NopenScript
```

NopenScript’in `e736e2198b79bcc078555677e192f260cce425d8` derleyicisi ve çalışma zamanı ile gerçek paketler sınandı. Gömülü Runtime tıklama, tema, Türkçe metin, tıklamalar arası durum ve izin reddi testlerinden geçti. Vulkan doğrulaması ve gerçek piksel karşılaştırması llvmpipe üzerinde yapıldı. NopenOS QEMU ekranında klavye ile `İzmir ışık` girildi ve Runtime bu metni ikinci denetime aktardı. Konuk resize, tema ve pencere kapatıp yeniden açma testleri KMS framebuffer çıktısını da denetler. Fiziksel Vulkan GPU ve ARM64 testleri açık. [NopenOS QEMU doğrulaması](https://github.com/nopenstudio/nopenos/blob/nopenium-native/tests/nopenium_qemu.py)
