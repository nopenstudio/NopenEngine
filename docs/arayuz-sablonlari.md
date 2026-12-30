# arayüz.nbl şablonları

[İlk pencere ve çalıştırma kılavuzu](arayuz-kullanim.md) hazır vitrinleri ve özel bir uygulamanın derlenmesini gösterir.

Uygulama `kat "arayüz".` bildirimiyle başlar. Bir `Pencere` veya bir sayfa şablonu kök olur. Bileşenler nesne bloğunda bildirilir. Düğmeler `tıkla`, giriş ve denetimler `değiş` fiiline olay gönderir.

| Kullanım | Şablonlar |
| --- | --- |
| Yerleşim | `Satır`, `Sütun`, `Izgara`, `Yan Menü`, `Üst Çubuk`, `Bölücü`, `Kaydırılabilir Liste` |
| Girdi | `Metin Girişi`, `Şifre Girişi`, `Kaydırıcı`, `Onay Kutusu`, `Seçim Kutusu`, `İlerleme Çubuğu` |
| Geri bildirim | `Rozet`, `İkon`, `Modal Pencere`, `Bildirim`, `Onay Kutusu Diyaloğu` |
| Sayfa | `Ayarlar Sayfası`, `Dosya Gezgini Şablonu`, `Durum Paneli Şablonu`, `Form Kartı Şablonu` |

- Ayarlar ve dosya sayfaları doğrudan bir `Yan Menü` aldığında menüyü sola, diğer bileşenleri sağa yerleştirir. Bir `Üst Çubuk` yol ile aramayı yan yana tutar. Durum paneli üst çubuğun altında metrikleri sütunlara dizer. Form kartı bir sayfa veya iç içe bir kart olarak etiketli alanları ortalar.
- `boşluk`, `iç boşluk`, `satır` ve `sütun` kapsayıcının DIP ölçülerini ve ızgara izlerini ayarlar.
- `aralık` alt sınır, üst sınır ve adım alır. `değer` seçimin sırasını veya denetimin değerini ayarlar. Seçimler 1’den, ilerleme 0’dan 1000’e kadar sayılır. `oku` denetimin değerini veya giriş metnini döndürür. `yer tutucu`, `odakla` ve `kaydır` giriş ve listeyi denetler.
- `açık` ve `kapalı` anahtarın veya onay kutusunun değerini ayarlar. `etkin` ve `pasif` girdiyi yönetir. `aç` ve `kapat` görünürlüğü ayarlar. Başka bir bileşene adıyla erişen olaylar `"Tema Örneği" >> alanı aç.` ve `"Tema Örneği" >> alanı kapat.` kullanabilir.
- `ikon`, SVG kaynak adını veya `ayarlar`, `klasör`, `ara`, `bilgi`, `uyarı`, `onay`, `kilit`, `ev`, `dosya`, `ızgara` adlarından birini alır. `renk` 24 bit RGB, `rol` ise `Birincil`, `İkincil`, `Hayalet`, `Tehlike`, `Başarı` veya `Uyarı` alır. Kök üzerinde `Karbon Tema >> tema.` veya `Aydınlık Tema >> tema.` yeterlidir.
- `Onay Kutusu Diyaloğu` başlığı `metin` ile, açıklamayı `İçerik` listesinin ilk öğesiyle alır. Düğmeler isteğe bağlı `onayla` veya `iptal et` fiilini çağırır ve diyaloğu kapatır.
- `Belirme` 160 ms, `Kayma` 184 ms, `Yay` 200 ms sürer. Bildirim yaklaşık 2,8 saniye görünür ve durgunken kapanış için tek bir uyanma planlar.

```sh
make preview document-apps test-templates
build/nopenium-preview --document build/document-ayarlar.app build/arayüz.nbl
build/nopenium-preview --document build/document-dosyalar.app build/arayüz.nbl
```

Vitrin kaynakları [Ayarlar](../examples/script/ayarlar.ns) ve [Dosyalar](../examples/script/dosyalar.ns) dosyalarındadır. `NUI_TEST_SCREENSHOTS` çıktı dizini verildiğinde `make test-templates` Vulkan karelerini PPM olarak yazar.

Belge köprüsü v1 düğüm alanlarını korur ve seçenekleri son liste alanı olarak okur. NPM2 sağlayıcı imzası ve önceki C yapılarının boyutları korunur. C ile belge sunan uygulamalar, çizim zamanlaması için `nui_document_animate` ve bekleme süresi için `nui_document_wake_ms` kullanabilir.
