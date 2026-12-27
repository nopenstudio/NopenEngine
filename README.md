# NopenUI · NE-UI-001

NopenUI, Nopen Engine içindeki C11 arayüz modülüdür. Panel, Stack, Grid, Text, Button ve TextBox denetimleri için measure/arrange yerleşimi, yeniden çizim sürümü, klavye odağı, UTF-8 girişi ve temalar sağlar. Vulkan çizim arka ucu ile NopenScript köprüsü ayrı hedeflerdir.

**Nopenium UI Preview** sistem çubuğunu, uygulama başlatıcıyı ve metin girişini bir SDL2 geliştirme penceresinde gösterir. `Tema değiştir`, `Notlar` ve `Ayarlar` düğmeleri derlenmiş NopenScript paketlerini çalıştırır. `Notlar`, metin kutusunun içeriğini durum satırına yazar. Tab ve Shift+Tab ile odak değişir. Ctrl+= ve Ctrl+- ile ölçek değiştirilir, Ctrl+0 otomatik DPI'ya döner. Esc pencereyi kapatır.

## Derleme

Grafik gerektirmeyen çekirdek için C11 derleyicisi ve GNU Make 4.3 veya üstü yeterlidir.

```sh
make all test
```

Önizleme için Linux Vulkan loader ve sürücüsü, Vulkan başlıkları, SDL2 ≥ 2.0.22, FreeType 2, DejaVu Sans, pkg-config, glslang, Python ≥ 3.10, .NET SDK 10 ve ayrı bir NopenScript checkout'u gerekir. Debian paketleri arasında `libvulkan-dev`, `libsdl2-dev`, `libfreetype-dev`, `fonts-dejavu-core` ve `glslang-tools` bulunur. Derleme, NopenScript çalışma ağacının dışındaki `build/` dizinine yazar.

```sh
git clone https://github.com/nopenstudio/NopenScript.git ../NopenScript
git -C ../NopenScript checkout --detach b9e8a447a0871559ac4b7f6bdb59d6b2d75f1495
make test-runtime preview NOPEN_SCRIPT=../NopenScript
make run NOPEN_SCRIPT=../NopenScript
```

`make smoke PREVIEW_ARGS=--hardware` ayrık veya entegre fiziksel Vulkan cihazı gerektirir. `make smoke` yazılım sürücüsüyle de çalışabilir. Özel bir font için `PREVIEW_ARGS='--font /yol/font.ttf'` kullanılabilir.

- [Nopenium ve Runtime entegrasyon sözleşmesi](docs/integration.md)
- [Test sonuçları ve açık kabul maddeleri](docs/verification.md)

## Yerel Nopenium hedefi

NopenOS konuk imajı, ayrı `native` hedefini kullanır.
[Yerel istemci, derleme ve testler](docs/native-nopenium.md) ·
[Lisans durumu](LICENSE.md) · [Üçüncü taraf lisans kaydı](docs/third-party.md)

## Nopenium Ayarlar & Notlar Vitrin

Modern tasarım token’ları, Vulkan SDF katmanı, C11 animasyon saati ve gerçek
NopenScript bağları `make showcase` ile derlenir.
[NE-UI-003 sözleşmesi, çalıştırma ve doğrulama](docs/modern-v1.md).
