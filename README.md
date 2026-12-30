# NopenEngine

NopenEngine, NopenOS ile çalışan C11 arayüz ve Vulkan çizim motorudur. NopenUI; yerleşim, klavye odağı, UTF-8 girişi, tema, analitik SDF simgeleri ve kısmi yenileme sağlar. NopenScript uygulamaları `arayüz.nbl` ile pencere, ayar sayfası, dosya gezgini, form ve durum paneli tanımlayabilir.

## Önce hangi yolu izlemeli?

| İş | Başlangıç |
| --- | --- |
| İlk NopenScript penceresini yazmak, derlemek ve açmak | [`arayüz.nbl` kullanım kılavuzu](docs/arayuz-kullanim.md) |
| Bileşenleri, fiilleri ve tema sabitlerini seçmek | [Şablon başvurusu](docs/arayuz-sablonlari.md) |
| 1920×1080 Ev ekranını NopenOS ile QEMU'da çalıştırmak | [Nopenium Yörünge kılavuzu](https://github.com/nopenstudio/nopenos/blob/main/docs/nopenium/orbit.md) |
| C11 veya Vulkan üzerinden arayüz gömmek | [Modern C arayüzü](docs/modern-v1.md) · [Runtime köprüsü](docs/integration.md) · [Vektör simge ABI'si](docs/icon-path-v1.md) |

## Linux üzerinde hızlı başlangıç

Çekirdek için C11 derleyicisi ve GNU Make 4.3+ yeterlidir. SDL önizlemesi için ayrıca .NET SDK 10, Python 3.10+, pkg-config, glslang, SDL2 2.0.22+, FreeType, DejaVu Sans, Vulkan geliştirme dosyaları ve Vulkan sürücüsü gerekir. Debian'da ilgili paketler arasında `libsdl2-dev`, `libfreetype-dev`, `fonts-dejavu-core`, `libvulkan-dev`, `mesa-vulkan-drivers` ve `glslang-tools` bulunur. Grafik cihazı olmayan Linux sistemlerinde Mesa lavapipe kullanılabilir.

```sh
git clone https://github.com/nopenstudio/NopenScript.git ../NopenScript
git -C ../NopenScript checkout --detach 4f4545c9e21d5c29c31b86c5668bd8926a364039
make -j2 preview document-apps
build/nopenium-preview --document build/document-ayarlar.app build/arayüz.nbl
```

`NOPEN_SCRIPT=/yol/NopenScript` ve `BUILD=/yol/çıktı` ile dizinleri seçebilirsiniz. `make test test-modern test-templates test-icons test-readback` çekirdek, gerçek belge uygulamaları ve Vulkan geri okumasını sınar. [Doğrulama kapsamı](docs/verification.md)

`make run` önceki sistem çubuğu ve Notlar önizlemesini açar. `make showcase` modern ayar vitrininin ayrı hedefidir. SDL önizlemesinde Tab ve Shift+Tab odak değiştirir. Ctrl+=, Ctrl+- ve Ctrl+0 DPI ölçeğini yönetir. Belge kipinde Esc seçimi veya modalı kapatır. Pencereyi kapatmak için pencere yöneticisini kullanın.

## Sürüm ve lisans

Sürüm sayfası her kayıt için desteklenen kaynak revizyonunu ve dağıtım kapsamını listeler. [NopenEngine Releases](https://github.com/nopenstudio/NopenEngine/releases)

NopenEngine kaynakları [Apache-2.0](LICENSE) ile lisanslanır. [Telif bildirimi](NOTICE) · [Üçüncü taraf lisans kaydı](docs/third-party.md)
