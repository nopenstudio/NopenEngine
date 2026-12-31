# NopenUI entegrasyonu

## Mimari dayanak

Nopen Engine ve Nopen Runtime, Magma Environments katmanında çalışır. Nopenium kabuğundaki uygulama normal kullanıcı yetkileriyle çalışır. GPU kullanımı, yüzey ve giriş izinlerini sağlayan host ile işletim sistemi tarafından sınırlandırılır. NopenUI süreç başına bir UI bağlamı kullanır ve Magma Core'a merkezi çizim veya girdi çağrısı eklemez. [NOS-ARCH-001 R1](https://github.com/nopenstudio/nopenos/blob/eb3f2a7c90778d7c726a5cf889181730d18b81e3/docs/architecture/NOS-ARCH-001.md) · [NOS-ARCH-002 R2](https://github.com/nopenstudio/nopenos/blob/eb3f2a7c90778d7c726a5cf889181730d18b81e3/docs/architecture/NOS-ARCH-002.md)

NopenOS API v1 ve v2'nin bağlam, sahiplik, kapalı varsayılan host yetkileri ve süreç içi Runtime kaydı sözleşmeleri incelendi. NopenUI kendi bağlamını oluşturur. Dosya, aygıt, ağ, politika ve sistem hizmetleri entegrasyonu host uygulamanın sorumluluğundadır. [API v1 başlığı](https://github.com/nopenstudio/nopenos/blob/eb3f2a7c90778d7c726a5cf889181730d18b81e3/api/v1/include/nopen_os_api1.h) · [API v2 başlığı](https://github.com/nopenstudio/nopenos/blob/eb3f2a7c90778d7c726a5cf889181730d18b81e3/api/v2/include/nopen_os_api2.h) · [NOS-API-001](https://github.com/nopenstudio/nopenos/blob/eb3f2a7c90778d7c726a5cf889181730d18b81e3/docs/architecture/NOS-API-001.md)

## Kütüphaneler ve sahiplik

| Hedef | Arayüz | Sorumluluk |
| --- | --- | --- |
| `libnopenui.a`, `libnopenui.so.1` | `nopenui/ui.h` | ABI 1, kontrol ağacı, layout, tema, olaylar ve çizim verisi |
| `libnopenui_vulkan.a` | `nopenui/vulkan.h` | Vulkan WSI yüzeyi, swapchain, pipeline, komutlar ve vertex belleği |
| `libnopenui_script.a` | `nopenui/script.h` | ABI 1.1 Runtime embedding, NPM2 ve izinli UI bağları |
| `nopenium-preview` | SDL2 + FreeType 2 | Host penceresi, DPI, giriş çevirisi ve glif rasterizasyonu |

`nui_create(NUI_ABI_VERSION, ...)` ABI uyumluluğunu denetler. Bağlam opaktır ve oluşturulduğu UI iş parçacığında kullanılır. Kontrol tanıtıcıları bağlama ait 64 bit sayısal kimliklerdir. Dizi yuvası ve tekrar kullanılmayan kimlik birlikte denetlenir. Kontrolü silmek alt ağacı da siler ve eski tanıtıcılarını geçersiz kılar. Nesne ve tamamlanmamış giriş durumu bağlam kapanışında bırakılır.

Yerleşim DIP birimindedir. Host, piksel boyutu ve ölçeği `nui_resize` ile iletir. Panel çocuklarını aynı içerik alanında katmanlar. Stack yön, aralık ve büyüme ağırlığı kullanır. Grid'in satır ve sütunları içerikten ölçülür ve kalan alanı paylaşır. `nui_visit` sıralı sınır, kırpma, stil ve metin verisini ödünç verir. Grafik gerektirmeyen çağıranlar yerleşik yaklaşık metin ölçüsünü kullanabilir. Önizleme gerçek glif ölçümünü FreeType ile yapar.

Host fare ve klavyeyi `nui_dispatch` ile iletir. Odak ve tıklama olayları sırayla `nui_poll` üzerinden tüketilir. TextBox tek satırda UTF-8 ekleme, Unicode skaleriyle silme ve imleç gezdirme, IME ön düzenleme ve kesinleşmiş giriş sağlar. Karmaşık yazı şekillendirme, iki yönlü düzen, grapheme kümesi düzenleme ve gelişmiş IME seçim aralıkları ileriki kapsamdır.

## Vulkan ve host sınırı

Host Vulkan instance uzantıları ile `nui_vk_host.surface` yüzey oluşturma callback'ini sağlar. Arka uç grafik ve sunumu birlikte destekleyen bir kuyruk ailesi seçer. Cihaz tipi için ayrık ve entegre GPU'lara öncelik verir. `--hardware` ile CPU ve sanal cihazlar elenir. WSI biçimi ve swapchain her yüzeye göre oluşturulur. Font katmanı glif kapsamasını üretir. Vulkan, panel, kenarlık ve glif geometrisini tek çizimle işler.

Yeniden çizim, UI sürümü değiştiğinde veya host yüzeyi yeniden sunum istediğinde yapılır. Önizleme tek uçuşta kare kullanır. Kare fence'i tamamlanmadan vertex belleği yeniden yazılmaz. Sunum semaforu swapchain görüntüsü başına tutulur. Boyut değişiminde swapchain yenilenir. Küçültülen sıfır boyutlu yüzey atlanır. Yüzey veya cihaz kaybında önizleme arka ucu kapatıp aynı UI bağlamıyla bir kez yeniden açar. Tekrarlanan hata işletim sistemine başarısız çıkış olarak döner.

SDL2 yalnız önizleme host'unda yer alır. Linux'ta SDL'nin X11 veya Wayland kullanması geliştirme penceresinin bir özelliğidir. Nopenium'un gelecekteki yerel host'u, kendi yüzey ve girdi sözleşmesini bu sınırdan bağlayabilir. Bu sürümün kapsamı UI istemcisi ve Vulkan çizim arka ucudur. Nopenium yerel görüntü protokolünün tanımlanması ve uygulanması açık mimari karardır.

## NopenScript ABI 1.1

Köprü `nopen_embed_register_native` ve `nopen_native_host_data` arayüzlerini kullanır. `ui/src/manifest.py`, `nopen.ui.npm2` ve aynı fiil tablosunun C bildirimini üretir. Resmî derleyici `--native-manifest` ve `--native-import` seçenekleriyle gerçek `.app` üretir. [NS-004 ABI 1.1 §6](https://github.com/nopenstudio/NopenScript/blob/4f4545c9e21d5c29c31b86c5668bd8926a364039/Specifications/NS-004-ABI-v1.1.md#6-c-native-abi-11) · [Embedding başlığı](https://github.com/nopenstudio/NopenScript/blob/4f4545c9e21d5c29c31b86c5668bd8926a364039/Runtime/include/nopen_embed.h) · [Native host bağlamı](https://github.com/nopenstudio/NopenScript/blob/4f4545c9e21d5c29c31b86c5668bd8926a364039/Runtime/include/nopen_native_context.h)

`nui_script_binding` bir olay türünü ve kaynak kontrolü bir `.app` dosyasına bağlar. Olayın türü ve kaynağı eşleşince host, UI iş parçacığında Runtime'ı çalıştırır. Her bağ kendi VM çalışma limitleri ve kalıcı 64 bit durum yuvasıyla başlar. Metin ve tema güncellemeleri başarıyla tamamlanan Runtime çağrısından sonra uygulanır. Script'e yalnızca aşağıdaki fiiller ve değerleri görünür.

| Fiil | NPM2 sembolü | Bağ |
| --- | --- | --- |
| Arayüz.olay | `olay` | Olay türü, `Tam Sayı` |
| Arayüz.girdi | `girdi` | Host'un seçtiği kontrolün metni |
| Arayüz.metin | `metin` | Host'un seçtiği kontrolün metnini günceller |
| Arayüz.tema, Arayüz.tema yaz | `tema`, `tema yaz` | Tema izniyle 0 karanlık, 1 aydınlık |
| Arayüz.durum, Arayüz.durum yaz | `durum`, `durum yaz` | Durum izniyle bağa özel `Tam Sayı` |

Önizlemede örnek bir NopenScript olay zinciri fare tıklaması, `NUI_CLICK`, gömülü Runtime, `nopen.ui` çağrısı, tema veya metin güncellemesi ve Vulkan sunumundan oluşur. `examples/preview/theme.ns` ve `examples/preview/launch.ns` bu zinciri kullanır. VM'ye Vulkan kaynağı, yerel bellek adresi veya yeni sistem yetkisi verilmez.

## NopenScript v2 kütüphane bağı

`make arayuz`, NopenScript `4f4545c9e21d5c29c31b86c5668bd8926a364039` ile `build/arayüz.nbl` paketini `--katı` modda üretir. `kat "arayüz".` ile şablonlar, miras alınan fiiller ve yerleşim/efekt sabitleri kullanılabilir. Bir uygulama üstte bir `Pencere` açar. İçindeki şablon bildirimleri otomatik olarak yerel NopenUI çocuklarına bağlanır.

`Fiil oluştur tıkla:` tıklamayı, `Fiil oluştur değiş:` giriş ve değer değişikliklerini karşılar. Olay fiilinde kendi denetiminin fiiline `bu'daki metin` gibi erişilebilir. Diğer denetimlerle adları üzerinden `yazı al`, `satır ekle` ve `alanı temizle` kullanılır. `Anahtar` ve `Çubuk` başlangıç değerini `ayarla` fiilinden alır. `Resim`, kare RGBA piksel satırlarını `İçerik` alanından alır ve 16×16 piksele kadar destekler.

`NopenUI.Document` uygulamanın nesne bildirimlerinden olay ve ağaç bağlarını üretir. `Liste oluştur Ad: { … }` bildiriminde arayüz listesi ile yerleşik `Liste` veri türünü bu adım ayırır. Üretilen kaynak standart derleyiciyle `--katı` modda derlenir. `nui_document_open` doğrulanmış `.app` ve `.nbl` dosyalarını yükler. Host `nui_document_input` ile girdiyi ve `nui_document_resize` ile ekranı günceller. C11 motoru olayları işler ve pencere beklerken kare üretmez. 15 fiilli mevcut NPM2 bildirimi [v2 mühür dosyası](../ui/src/nopen.ui-v2.sha256) ile doğrulanır.

Örnekleri derleyip çalıştırmak için `NOPEN_SCRIPT` değişkenini belirtilen NopenScript çalışma ağacına yöneltin.

```sh
make NOPEN_SCRIPT=../NopenScript document-apps preview
build/nopenium-preview --document build/document-recete.app build/arayüz.nbl
build/nopenium-preview --document build/document-sohbet.app build/arayüz.nbl
make NOPEN_SCRIPT=../NopenScript test-document test-runtime
```

`test-document` Vulkan üzerinde gerçek girdiyi, ağaç bağlarını, iki UTF-8 Sohbet iletisini ve boşta sıfır kareyi denetler. `test-runtime` mevcut NPM2 köprüsünü sınar.

## NE-UI-005

`nui_grid_tracks` satır ve sütunlara sabit DIP, içerik boyutu veya kesirli ağırlık verir. `nui_grid_span`
bir çocuğun kapladığı iz sayısını ayarlar. `nui_layer` çizim ve isabet sırasına aynı Z-index değerini uygular.
`ScrollView` içindeki doğrudan çocuklar yapışkan başlık olarak işaretlenebilir. Safe area kenarlarını
`nui_safe_area` ile host iletir.

Nopenium, FreeType bellek işlemlerini bağlama ait sabit havuzda karşılar. Açılışta Latin ve Türkçe glifler
için bir MSDF atlası yükler. Atlas dışındaki glifler havuzdaki raster önbelleğini kullanır. Yerleşim,
çizim listesi ve efektler için kare sırasında sistem bellek ayırıcısına ihtiyaç duyulmaz.
Vulkan sürücüsünün dahili bellek yönetimi uygulama sayacının kapsamı dışındadır.

Cam yüzeyi, sahnenin belirtilen ön bölümünü dörtte bir çözünürlükte önbelleğe alır. Bu katman değişince
bir çizim alt katmanı oluşturur, bir çizim Kawase örneklemesini yapar ve bir çizim sahneyi sunar.
Önbellek geçerliyse sahne tek instanced çağrıyla çizilir. `NOPENUI_PIL_TASARRUFU` camın bulanıklığını devre dışı
bırakır ve parçacık sayısını 32'den 8'e indirir. Orbit'te F12 ve `NOPENUI_DEVTOOLS` hasar alanını, düzen sınırlarını,
çizim sayısını ve CPU yerleşim süresini gösterir.

`nui_script_binding_v3` host tarafından seçilen iki denetime izin verir. `ızgara` ızgara çocuğunun
satır ve sütun yayılımını ayarlar. `ışıltı` RGBA rengini ve DIP yayılımını alır. `örnek ekle`
0–1000 aralığında bir örnek ekler, `parçacık` 250–450 ms süreli bir olay başlatır. Host olayı
`nui_poll` ile çeker ve VM'yi UI çağrı yığınının dışında çalıştırır. `olay bekle` VM'ye o olayın türünü verir.
Başarısız bir VM çalıştırmasında bekleyen değişiklikler uygulanmaz.

## NE-UI-005c

`nopenui/crimson.h` ortak paleti, kart ve düğme stillerini, durum rozetlerini ve renk bağımsız
vektör ikon geometrisini sunar. `NUI_TEXT_BOLD` modern çizicide açılışta yüklenen ikinci yazı
ağırlığını seçer. Normal ve kalın MSDF glifleri tek dokuda saklanır. Orbit derlemesi ve JPEG
duvar kâğıdı çözümleme yolu libjpeg-turbo gerektirir.

`nui_vk_load_wallpaper` sRGB duvar kâğıdını cihazda saklar. Arka plan örneği görünüm oranını koruyarak
ekranı doldurur ve camın alt katmanında da kullanılır. Kısmi çizimde aynı doku örneklenir.

## Android yüzeyi

Android uygulamaları `android/CMakeLists.txt` dizinini `nopen_runtime` ve
FreeType CMake hedeflerinden sonra ekler. `nui_document_open_memory` belgeyi
uygulama belleğindeki APP ve NBL paketlerinden yükler.
`nui_android_surface` her Android yüzey değişiminde çağrılır. Yüzeyi
ayırmak için pencere olarak `NULL` verilir. Belge ve sunucu aynı UI
iş parçacığına aittir. `nui_android_frame` değişmeyen belgeyi tekrar çizmez
ve beklenebilecek süreyi döndürür. Donanım Vulkan yüzeyi açılamazsa
çağıran uygulama hata sonucunu kullanıcıya sunabilir.

Metin girişinde Enter, `NUI_SUBMIT` üretir. Belge şablonundaki
`gönder` fiili bu olaya bağlanır. Bir pencere `renk düzeni` fiiliyle
11 RGB tamsayısından oluşan palet verebilir. Renk sırası tuval, yüzey,
yükselti, kart, vurgu, tehlike, başarı, metin, ikincil metin, çizgi,
vurgu üstü metindir.
