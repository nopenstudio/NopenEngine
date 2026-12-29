# NE-UI-003 · NopenUI modern tasarım sistemi

`ui-modern-v1`, PR #2’nin `3f33a245da5c895a774fd085b14ba391eaecdedd` ucunu temel alır. C ABI 1 ve önceki yapıların yerleşimi korunur. NopenScript derleyicisi ve Runtime için sınanan revizyon `e736e2198b79bcc078555677e192f260cce425d8`’dir. Yerel vitrin, NopenOS PR #8’in NPI 1 protokolünü kullanır. [Motor tabanı](https://github.com/nopenstudio/NopenEngine/pull/2) · [NopenOS tabanı](https://github.com/nopenstudio/nopenos/pull/8)

| Katman | Sözleşme |
| --- | --- |
| `nopenui/modern.h` | Sürümlü görünüm, yer tutucu, görünürlük, değer, token, animasyon saati ve v3 paint ziyaretçisi. Önceki v1/v2 paint ziyaretçileri ayrı kalır. |
| Flex / Split | Flex yön, boşluk, iç kenar, büyüme, küçülme ağırlığı ve çapraz hizalama kullanır. Split ilk bölmenin ölçüsünü ayırır ve diğer bölmeye kalanı verir. |
| Bileşenler | Birincil, ikincil, hayalet ve tehlike düğmeleri, metin girişi, Switch, Slider, Progress, Tabs, ScrollView, Card ve Badge. Kaydırma ve sürükleme konum ivmesi ile pill scrollbar, sınırda esneme ve sonlu sönüm kullanır. |
| Tipografi | Display 34, başlık 22, gövde 16 ve ikincil etiket 13 DIP. FreeType glif ölçüsü ve piksel hizalı kapsama. Türkçe UTF-8, metin seçimi, yer tutucu ve UTF-8 sınırında ellipsis. Odak ve metin hareketinden sonra caret bir kez yumuşak biçimde yanıp sabitlenir. |
| `nui_vk_shape_v1` | Tek instanced Vulkan çiziminde kutu, kenarlık, highlight, dikey gradyan ve dört bağımsız köşe. Yükselti için fragment shader analitik Gaussian uygular. Şekil kendi dikdörtgen sınırına ve en yakın iki yuvarlatılmış üst sınıra göre kırpılır. Vulkan scissor hedef alanını sınırlar. |
| Çerçeve | GPU ile yuvarlatılmış istemci çerçevesi ve açılış/kapanış ölçek ile opaklık geçişi. SDL geliştirme host’u çerçevesiz pencere açar. NPI üst çerçevesi ve pencere politikası NopenOS PR #8’deki davranışı kullanır. |
| Animasyon | Hover ve odakta 150–155 ms, basmada 120 ms, temada 200 ms kübik geçiş. Switch, Slider, Progress ve Tabs için 220 ms kritik sönümlü yay, son örnekte kesin son değer. NopenScript yalnız olaylarda çalışır. |

Slot ve tür kontrolleri bütün yeni tanıtıcı girişlerinde uygulanır. `nui_get_value` hedefi, `nui_get_animated_value` sunulan değeri okur. Slider ve Progress [0,1], Switch {0,1}, Tabs sıfır tabanlı tam sekme sırası kullanır. Eski yapı ve `nui_script_open` giriş noktası aynı kalır. `nui_script_open_v2`, erişilecek değer denetimlerini host’un tek tek belirtmesini gerektirir. Yeni NPM2 fiilleri `Arayüz.bileşen` (olay kaynağının bileşen türü), `Arayüz.değer` ve `Arayüz.değer yaz`dır. Değerler NopenScript’e binlik tamsayı olarak taşınır. Düğme ve metin alanı için mevcut olay ve metin fiilleri kullanılır. Değer yazımı Runtime başarılı olduktan sonra uygulanır.

## Vitrini derleme

NE-UI-001/002’nin mevcut ücretsiz bağımlılıkları yeterlidir. SDL2 yalnız geliştirme host’u, FreeType ortak glif katmanı ve Vulkan çizim arka ucudur. QEMU çekirdeği, DRM/KMS aygıtları ve NPI imajı için PR #8’deki tarifi kullanın. [NopenOS imaj komutları](https://github.com/nopenstudio/nopenos/blob/nopenium-native/docs/nopenium/preview.md)

```sh
make showcase NOPEN_SCRIPT=../NopenScript
make run-showcase NOPEN_SCRIPT=../NopenScript
make verify-showcase NOPEN_SCRIPT=../NopenScript
```

Vitrinde Ctrl+= ve Ctrl+- kesirli DPI’yı değiştirir, Ctrl+0 otomatik ölçeğe döner. Tab ve Shift+Tab odak değiştirir. Slider ok tuşlarıyla da hareket eder. Tekerlek ve sürükleme not listesini kaydırır. Sekmeler tüm etkin notları, sabitlenenleri ve arşivi seçer. Not başlığını yazıp `Not ekle` düğmesine basmak gerçek Runtime paketiyle oturumdaki ilk notu günceller.

İsteğe bağlı SDL’siz NPI vitrinini oluşturmak için NopenOS’un `nopenium-client` arşivini kurduktan sonra aşağıdaki hedefi kullanın. NopenOS tarafından üretilen staging alanına ek dosyalar kopyalanır. Standart imaj ve NE-UI-002 testleri bu ek dosyalar olmadan kullanılabilir.

```sh
make native-showcase NOPEN_OS=../NopenOS NOPEN_SCRIPT=../NopenScript
install -m 755 build/nopenium-showcase-npi ../NopenOS/build/nopenium-root/bin/
install -m 644 build/show-dark.app build/show-opacity.app build/show-notice.app \
  ../NopenOS/build/nopenium-root/usr/share/nopenium/
```

Staging tarifine yeni derlenen `nopenium-desktop`, Runtime ve `launch.app` dosyaları verilmelidir. İmajı yeniden paketleyip `nopenium=tr` ile açın. Kabuktaki Notlar başlatıcısı ek vitrin paketini açar. NPI 1’de fare hareketi ve sürükleme vardır. Tekerlek iletimi SDL host’ta sınanır.

## Doğrulama

```sh
make test test-modern test-runtime test-readback NOPEN_SCRIPT=../NopenScript
VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation \
  make smoke verify-showcase NOPEN_SCRIPT=../NopenScript
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 \
  VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation \
  make BUILD=build/sanitize SANITIZE=1 test test-modern test-runtime test-readback smoke verify-showcase \
  NOPEN_SCRIPT=../NopenScript
mkdir -p build/evidence
build/nopenium-showcase build --capture build/evidence
```

`--capture` gerçek Vulkan readback ile karanlık ve aydınlık PPM dosyaları, Switch’in 0/90/230 ms örnekleri ve 1,25×/1,50× çıktıları üretir. PNG dönüşümü standart bir görüntü dönüştürücüyle yapılabilir. Piksel regresyonu bağımsız köşeleri, gradyan, Gaussian gölge ve iç içe kırpma davranışını örnekler. Stres testi 400 tema/DPI değişimi, geçersiz tanıtıcılar, bileşen değerleri, odak ve kaydırma içerir.

`--verify`, Vulkan FIFO sunum sayacını 350 ms boşta, olayla başlayan animasyon ve sonraki 450 ms boşta pencerelerinde denetler. Geliştirme host’u aktif animasyonda ekran yenileme aralığına göre kare ister. Sessiz durumda SDL olay bekleyişine, NPI istemcisi ise süresiz `poll` çağrısına geçer. CPU ölçümü yerleşim, geometri üretimi ve Vulkan tampon/komut kaydı sürelerini ayrı yazar. GPU, acquire, FIFO ve sürücü bekleme süreleri CPU metriğinden ayrıdır. Fiziksel GPU ve 60 Hz’de her VSync’te sunum doğrulaması ayrı kabul kapılarıdır. Karmaşık yazı şekillendirme, sistem genelinde IME ve yardımcı teknoloji platform köprüleri NE-UI-002’nin açık kapsamı olarak kalır.
