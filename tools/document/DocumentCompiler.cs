using System.Text;
using System.Text.Encodings.Web;
using System.Text.Json;
using Nopen.Compiler.Syntax;
using Nopen.Compiler.V07;

namespace NopenUI;

public static class DocumentCompiler
{
    public static string Prepare(byte[] libraryBytes, byte[] sourceBytes, string sourceName,
        Func<string, string> normalize)
    {
        var library = Read(libraryBytes, "arayuz.ns");
        var app = Read(sourceBytes, sourceName);
        var prototypes = library.Statements.OfType<V07ObjectDeclStmt>()
            .ToDictionary(declaration => NameKey(declaration.RawName), StringComparer.Ordinal);
        var top = app.Statements.OfType<V07ObjectDeclStmt>().ToArray();
        foreach (var declaration in top)
            if (!prototypes.TryAdd(NameKey(declaration.RawName), declaration))
                throw new ArgumentException($"'{declaration.RawName}' şablon adı zaten kullanılıyor.");
        var windows = top.Where(declaration => Inheritance(declaration).Contains("Pencere")).ToArray();
        if (windows.Length != 1)
            throw new ArgumentException("Bir arayüz uygulaması bir üst Pencere oluşturur.");

        var nodes = new List<(uint Id, uint Parent, string Path, V07ObjectDeclStmt Decl, bool Click, bool Change, bool Submit, string? ConfirmAction)>();
        Add(windows[0], "", 0, 0);
        // The v2 compiler reserves Liste for the data type. In a document's
        // block declaration, qualify the UI meaning with its prototype name.
        var output = new StringBuilder();
        int offset = 0;
        foreach (var alias in ListTypes(app.Statements).OrderBy(span => span.Start.ByteOffset))
        {
            output.Append(Encoding.UTF8.GetString(sourceBytes.AsSpan(offset, alias.Start.ByteOffset - offset)));
            output.Append("Satır Listesi");
            offset = alias.End.ByteOffset;
        }
        output.Append(Encoding.UTF8.GetString(sourceBytes.AsSpan(offset)));
        output.AppendLine();
        foreach (var node in nodes)
            output.AppendLine($"{node.Id} >> {node.Path}'daki eşle.");
        foreach (var node in nodes)
        {
            if (node.Click)
                output.AppendLine($"((>> olay seç) = {Event(node.Id, 0)}) ise {{ {node.ConfirmAction ?? $">> {node.Path}'daki tıkla."} }}");
            if (node.Submit)
                output.AppendLine($"((>> olay seç) = {Event(node.Id, 2)}) ise {{ >> {node.Path}'daki gönder. }}");
            if (node.Change)
                output.AppendLine($"((>> olay seç) = {Event(node.Id, 1)}) ise {{ >> {node.Path}'daki değiş. }}");
        }
        foreach (var node in nodes)
        {
            var events = (node.Click ? 1 : 0) | (node.Change ? 2 : 0) | (node.Submit ? 4 : 0);
            output.AppendLine($"{node.Parent}, {events}, {Quote(node.Decl.RawName)} >> {node.Path}'daki sahnele.");
        }
        return output.ToString();

        IEnumerable<string> Inheritance(V07ObjectDeclStmt node)
        {
            var seen = new HashSet<string>(StringComparer.Ordinal);
            while (node.DeclaredType is { } type && prototypes.TryGetValue(NameKey(type.RawName), out var parent))
            {
                if (!seen.Add(parent.CanonicalName))
                    throw new ArgumentException($"'{node.RawName}' şablon zinciri döngü oluşturuyor.");
                yield return NameKey(parent.RawName);
                node = parent;
            }
        }

        void Add(V07ObjectDeclStmt node, string owner, uint parent, int depth, string? dialog = null, string[]? hooks = null)
        {
            if (nodes.Count == 256 || depth == 24)
                throw new ArgumentException("Arayüzün bileşen sınırı aşıldı.");
            string path = owner.Length == 0 ? node.RawName : owner + "'daki " + node.RawName;
            uint id = (uint)nodes.Count + 1;
            var members = Inheritance(node).Reverse()
                .SelectMany(name => prototypes[name].Body ?? [])
                .Concat(node.Body ?? []).ToArray();
            var verbs = members.OfType<V07CallableDeclStmt>().Select(method => method.CanonicalName).ToArray();
            string? action = null;
            if (dialog is not null && owner == dialog && NameKey(node.RawName) == "Kapatma Düğmesi")
                action = $">> {dialog}'daki kapat.";
            if (dialog is not null && owner == dialog + "'daki İşlemler" &&
                NameKey(node.RawName) is "Onayla" or "İptal")
            {
                string handler = NameKey(node.RawName) == "Onayla" ? "onayla" : "iptal et";
                action = hooks!.Contains(handler) ? $">> {dialog}'daki {handler}. " : "";
                action += $">> {dialog}'daki kapat.";
            }
            nodes.Add((id, parent, path, node, action is not null || verbs.Contains("tıkla"), verbs.Contains("değiş"), verbs.Contains("gönder"), action));
            if (Inheritance(node).Any(name => name is "Onay Kutusu Diyaloğu" or "Modal Pencere"))
            {
                dialog = path;
                hooks = verbs;
            }
            foreach (var child in members.OfType<V07ObjectDeclStmt>())
                if (Inheritance(child).Contains("Bileşen"))
                    Add(child, path, id, depth + 1, dialog, hooks);
        }

        string NameKey(string name) => normalize(string.Join(' ', name.Split([' ', '\t'], StringSplitOptions.RemoveEmptyEntries)));
    }

    // Preserve the event IDs of packages compiled before the larger node limit.
    static uint Event(uint id, uint kind) =>
        id <= 96 ? (kind == 2 ? 257 + id : id * 2 + kind) : 1024 + id * 4 + kind;

    static IEnumerable<SourceSpan> ListTypes(IEnumerable<V07Stmt> statements)
    {
        foreach (var node in statements.OfType<V07ObjectDeclStmt>())
            if (node.Body is { } body)
            {
                if (node.DeclaredType is { CanonicalName: "liste" } type)
                    yield return type.Span;
                foreach (var child in ListTypes(body))
                    yield return child;
            }
    }
    static V07Program Read(byte[] bytes, string name) => V07Parser.Parse(SourceText.FromUtf8(bytes, name));

    private static string Quote(string value) =>
        "\"" + JsonEncodedText.Encode(value, JavaScriptEncoder.UnsafeRelaxedJsonEscaping) + "\"";
}
