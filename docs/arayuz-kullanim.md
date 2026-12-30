# NopenScript ile ilk NopenUI penceresi

Bu kılavuz Linux SDL2/Vulkan önizlemesini kullanır. `arayüz.nbl` şablonları, olay fiillerini NopenEngine'in belge çalışma zamanına bağlar. Uygulama kaynağı bir `.ns` dosyasıdır. NopenEngine belge derleyicisi bileşen ağacını üretir ve NopenScript derleyicisi bunu `.app` paketine çevirir.

## Hazır vitrinleri çalıştırın

[Depo kurulumunu](../README.md#linux-üzerinde-hızlı-başlangıç) tamamlayın ve NopenEngine kökünde çalışın.

```sh
make -j2 preview document-apps
build/nopenium-preview --document build/document-ayarlar.app build/arayüz.nbl
build/nopenium-preview --document build/document-dosyalar.app build/arayüz.nbl
```

Ayarlar vitrini anahtar, kaydırıcı, açılır seçim ve modalı gösterir. Dosyalar vitrini arama alanını, kaydırılabilir listeyi, formu ve bildirimi birleştirir. [Ayarlar kaynağı](../examples/script/ayarlar.ns) · [Dosyalar kaynağı](../examples/script/dosyalar.ns)

## Kendi uygulamanızı oluşturun

Aşağıdaki içeriği NopenEngine köküne göre `build/merhaba.ns` dosyasına yazın. Bir `Pencere` kökü seçin. Her bileşenin bildirim adı, olayların bileşeni bulmak için kullandığı addır. Ekran yazısını `metin` ile ayarlayın.

```nopenscript
kat "arayüz".

Pencere oluştur Karşılama: {
    Düğme oluştur Selamlama: {
        "Merhaba" >> metin.
        Fiil oluştur tıkla: { "NopenUI çalışıyor" >> bu'daki metin. }
    }
}
```

Hazır vitrinleri üreten hedef, aşağıdaki araçları ve `nopen.ui.tree.npm2` sağlayıcı manifestini de oluşturur. Bash altında çalıştırın.

```bash
dotnet build/document-compiler/NopenUI.Document.dll \
  ui/script/arayuz.ns build/merhaba.ns build/merhaba-belge.ns

kopru=(--native-manifest build/nopen.ui.tree.npm2)
for fiil in düğüm olay girdi ekle temizle yenile 'adlı girdi' 'adlı ekle' 'adlı temizle'; do
  kopru+=(--native-import "Köprü.$fiil" nopen.ui.tree "$fiil")
done

dotnet build/compiler/Nopen.Compiler.dll compile build/merhaba-belge.ns \
  --katı --reference build/arayüz.nbl "${kopru[@]}" -o build/merhaba.app
build/nopenium-preview --document build/merhaba.app build/arayüz.nbl
```

Düğme tıklandığında ekranda **NopenUI çalışıyor** görünür. Ekrana satır, metin girişi veya bildirim eklemek için [bileşen ve fiil başvurusunu](arayuz-sablonlari.md) kullanın. `--katı`, kaynak adlandırma uyarılarını derleme hatasına dönüştürür.

## Çalışma zamanı ve doğrulama

`build/arayüz.nbl` kitaplığı şablonları taşır. `.app` ve aynı derlemeden gelen kitaplık belge sunucusuna birlikte verilir. `nopen.ui.tree`, NopenEngine'in belge sunucusunun kaydettiği NPM2 sağlayıcısıdır. `düğüm` fiili çözümlenemiyorsa yukarıdaki manifest ve dokuz `--native-import` seçimini kontrol edin. Üretilen `build/merhaba-belge.ns` dosyasındaki bileşen eşlemeleri belge derleyicisinin çıktısıdır.

```sh
make test-templates test-icons test-readback
```

`test-templates` Reçete, Sohbet, Ayarlar ve Dosyalar uygulamalarını çalıştırır. Pencere açmadan Vulkan karelerini kaydetmek için önce çıktı dizinini oluşturun ve `NUI_TEST_SCREENSHOTS=/yol/çıktı make test-templates` çalıştırın. Durağan sahne 0 FPS’de bekler. Modal ve bildirim gibi bir geçişi başlatmak için ilgili düğmeyi kullanın.

NopenOS initramfs hazırlığı ve `--document-engine` ile salt okunur paketleme için [Nopenium Yörünge kılavuzuna](https://github.com/nopenstudio/nopenos/blob/main/docs/nopenium/orbit.md) bakın. Genel `.nbl` üretme ve dışarıdan alınan bir kütüphaneyi kullanma akışı [NopenScript kitaplık kılavuzunda](https://github.com/nopenstudio/NopenScript/blob/main/docs/kitaplik-kullanimi.md) yer alır.
