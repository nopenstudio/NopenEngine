# NopenUI mobil profil

NopenScript çalışma zamanı ile NopenEngine revizyonlarını birlikte sabitleyin. CI kullanılan çalışma zamanı revizyonunu gösterir. `make arayuz-mobile` resmî `build/mobile/arayüz.nbl` ve belge hazırlama aracını üretir. `scripts/build-document.sh src/main.ns build/main.app src/ekran-giris.ns` işaretleyici bölümler veya kaynak budaması olmadan normal .ns dosyalarını hazırlar ve --katı ile derler. Belgeye yalnızca tek kök Pencere ekleyin. Ekran şablonları normal kaynak dosyalarında tanımlanır. Tam profil için `NOPEN_UI_PROFILE=full` ve `make arayuz` kullanılabilir.

## Mobil form

Sekme içinde başlık Düğmeleri ve onlara sırayla karşılık gelen Sekme Panelleri bulunur. Seçim sıfır tabanlıdır. Birincil görünüm ve açık panel seçili değerden türetilir. Fiziksel yön tuşları seçim değişikliğini aynı belge olayıyla iletir. İlk başlık dizisine karşılık gelen paneller ayrı bir dizidir ve eşit sayıda olmalıdır.

Bir olay işleyicisinden `"Giriş", 1 >> sekmeyi seç.` çağrısıyla bileşen adına göre seçim yapılabilir. Geçerli seçim olay başarıyla bittiğinde panel, görünüm ve erişilebilirlik durumuna birlikte uygulanır.

Metin Girişi ve Şifre Girişi tek Alan Eylemi kabul eder. Yapıştırma Eylemi hostun açıkça kayıt ettiği pano okuyucusunu çağırır. Parola Gözü kendi alanını açar. Bir alanın gönderme olayı `Fiil oluştur gönder` ile tanımlanır. Gönderim amacı alanın değeri ile belirtilir. Sıfır Tamam, bir Ara, iki Gönder anlamına gelir. `alan metni yaz` adlı metin düğümünü başarılı belge olayının sonunda günceller.

Native Android kabuğu `nui_document_controls` ile değer içermeyen erişilebilirlik anlık görüntüsü okuyabilir. Odak kimliği, seçim başı ve sonu ve UTF-8 metin yalnızca etkin düzenleyici giriş bağlantısına aktarılır. Bileşene özel ölçü veya metin koşulu hostta yer almaz.

## Geliştirme tanısı

`nui_document_last_diagnostic` belge olayının kodunu, modülünü, sayısal bileşen kimliğini, kaynak eşleme satırını, adımları, görünür ve toplam düğümleri, nanosanise olarak VM süresini, tepe belleği ve çağrı çerçevelerini verir. Kaynak eşlemesi bulunmadığında satır sıfırdır. `E_VERIFY_LIMIT` doğrulayıcı sınırını, `E_VM_STEP_LIMIT` çalışma zamanı sınırını belirtir. Ağ zaman aşımı host veya uygulamanın ağ katmanında `E_NETWORK_TIMEOUT` olarak ele alınır. Belge bu durumu VM adım hatası olarak yeniden sınıflandırmaz. Varsayılan sınır 60.000 adım olarak korunur. Sayısal tanı alanları kullanıcı girdisi ve çalışma zamanı hata metni içermez.

Mobil profil sınırlı ve eklemeli bir arayüz alanı sunar. Desteklenmeyen şablon adları katı derlemede tanı verir. Önceki belge paketlerinde olay numaraları ve mevcut sağlayıcı manifestleri korunur.
