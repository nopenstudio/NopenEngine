# NopenUI vektör simgeleri

`ui/assets/icons` dizinindeki 64 SVG, 24×24 koordinat alanını ve 1,75 birim beyaz çizgiyi kullanır. Çizimler sağlanan görsel referans üzerinden elle hazırlandı. Durum aileleri dört Wi-Fi, dört ses, dört batarya, şarj ve açık/kapalı kilidi kapsar.

`ui/assets/compile_icons.py` açık `M/L/H/V/A/Z` komutlarını ve `circle` öğelerini doğrular. Derleme sırasında üretilen `icon_geometry.h` segmentleri, dairesel yayları ve daireleri C11 tablosunda taşır. `nui_icon_get_path_v1` değişmez geometriyi verir. Önceki `nui_icon_visit` çağrıları aynı veri üzerinden 16×16 segmentler alır.

Vulkan tabloyu başlangıçta tek salt okunur depolama tamponuna yükler. `NUI_VK_SHAPE_ICON_PATH_V1` bir simgeyi tek şekil örneğiyle işler. Fragment gölgelendiricisi en yakın ilkelin uzaklığını değerlendirir ve örnek rengini fiziksel piksel kapsamasıyla karıştırır. Türler, cam ve normal şekil geçişlerinde aynı şekilde kullanılır.

`nui_icon_raster_v1` çağıranın A8 tamponunu Vulkan bağlamı veya heap tahsisi olmadan doldurur. `make test-icons` bu yolla 8×8 önizleme üretir ve Vulkan çıktısını %100, %125, %150, %200 ve 3840×2160 hedef üzerinde karşılaştırır.
