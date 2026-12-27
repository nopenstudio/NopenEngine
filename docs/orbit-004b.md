# NE-UI-004b · Nopenium çalışma alanı

Bu dal NopenEngine PR #4 ve NopenOS PR #11 üzerinde çalışır. NopenOS'ta `nopenium=orbit` ile başlatılır. [NopenOS imaj yönergesi](https://github.com/nopenstudio/nopenos/blob/feat/nopenium-orbit-004b/docs/nopenium/orbit-004b.md) eşlenik dalın kurulumunu ve yerel QEMU testini açıklar.

## Çalışma alanları

- Ev açılışta seçilir. Magma sayaçlarının yanında Not Defteri'nin görevleri görünür. Kutular yapıldı durumunu değiştirir ve liste tekerlekle kaydırılır.
- Nopenium'un sol üst Uygulamalar düğmesi Nopen Studio'nun sağladığı ikonun 32 piksel sürümünü kullanır. NopenApps kurulu Not Defteri paketini listeler ve açar. Görev Yöneticisi bu menüdedir. Yörünge ve bölünmüş sahne hareketleri korunur.
- Windows ve Android var olan kapalı adaptörleri açar.
- Üs, son komutları ve NopenOS yönetici aracının durumunu gösterir. `Home` geçmişten komut alır. `ortam durum`, `servis durum`, `dondur`, `uyandır` ve `kapat` kullanılabilir. Sistem işlemleri `servis durdur nopenium`, `yeniden başlat` ve `sistemi kapat` komutlarıyla hazırlanır. `onayla` isteği root oturumuna gönderir. `iptal` bekleyen isteği kaldırır.

Not Defteri'nin ekleme olayı mevcut NopenScript Runtime bağlantısından geçer. Kabuk dosyanın tek yazarıdır. Varsayılan dosya `/run/nopenium/user-2100/notes.tsv` olduğundan oturum sürelidir. Kalıcı bir konum için kabuğu `NOPENIUM_NOTES_FILE` ile başlatın. Hazır kurulum en son 24 görevi saklar. Bir görev en fazla 160 UTF-8 baytı içerir.

Görev Yöneticisi yalnızca kullanıcının açtığı uygulamaları üretir. CPU ve RSS Linux sayaçlarından alınır. Satır seçimi başlatıcı ve alt süreçleri gösterir. Her uygulama ayrı POSIX oturumunda ve süreç grubunda çalışır. Delege edilmiş cgroup mevcutsa dondurma onu kullanır. Sistem servisleri salt okunur gösterilir. Önizleme donanım sayacını sunmayan aygıtlar için ölçüm uydurmaz.

## Vulkan hasar yolu

Önceki ve yeni SDF komutlarındaki görünür dikdörtgenler birleştirilir. Geometriye glif sınırları, kırpma, yumuşatma payı ve gölge yayılımı dahildir. Hareket veya boyut değişiminde tam çizim yapılır. Bekleyen değişiklik yoksa kare gönderilmez. Kokpit ve Görev Yöneticisi telemetriyi en fazla saniyede bir örnekler.

Kısmi çizim önceki GPU görüntüsünü `VK_ATTACHMENT_LOAD_OP_LOAD` ile korur. `renderArea` ve `vkCmdSetScissor` birleşik hasarla sınırlıdır. Bu bölgedeki arka plan temizliği eski yarı saydam katmanların yeniden karışmasını önler. Vulkan okuma aktarımı aynı bölgeyle sınırlıdır. WSI sekiz karelik hasar geçmişinden gelen görüntünün yaşını onarır ve destek varsa `VK_KHR_incremental_present` bilgisi gönderir. Yerel DRM/KMS broker'ı iki tamponun geçmişini birleştirir ve desteklenen sürücüde atomik `FB_DAMAGE_CLIPS` özelliğini kullanır. Vulkan görüntüsü ile KMS arasındaki mevcut mühürlü tam tampon aktarımı korunur. Yörünge izdüşümü CPU üzerinde birleştirilir.

```sh
make NOPEN_OS=../NopenOS NOPEN_SCRIPT=../NopenScript orbit
NOPENIUM_ORBIT_FONT=/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf \
  VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation \
  make NOPEN_OS=../NopenOS NOPEN_SCRIPT=../NopenScript test test-modern test-runtime test-readback test-orbit
```

`test-orbit`, tek telemetri değişikliğinde hasarı toplam ekranın %15'iyle sınırlar. `LOAD_OP_LOAD` kullanıldığını ve tam çizime karşı bütün piksellerin eşitliğini sınar. Test ayrıca boşta kare sayısını, Yörünge'yi, %62 bölme ve ayırmayı, gerçek süreç grubunun yalıtımını, not dosyasını ve Türkçe Runtime etkileşimini doğrular. Görseller `build/orbit-captures` dizinine yazılır.
