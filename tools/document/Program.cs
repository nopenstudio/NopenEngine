using System.Text;
using Nopen.Compiler.Syntax;
using NopenUI;

try
{
    if (args.Length < 3)
        throw new ArgumentException("Kullanım: NopenUI.Document ARAYÜZ.ns UYGULAMA.ns ÇIKTI.ns [EKRAN.ns...]");

    // Compile normal source modules together. The parser, rather than an
    // application-specific textual delimiter, discovers their declarations.
    var source = args.Length == 3 ? File.ReadAllBytes(args[1]) :
        Encoding.UTF8.GetBytes(string.Join("\n", args[3..].Append(args[1]).Select(File.ReadAllText)));
    var document = DocumentCompiler.Prepare(File.ReadAllBytes(args[0]), source,
        Path.GetFileName(args[1]), name => name.Normalize(NormalizationForm.FormC));
    File.WriteAllText(args[2], document, new UTF8Encoding(false));

}
catch (SourceException error)
{
    var diagnostic = error.Diagnostic;
    Console.Error.WriteLine($"{diagnostic.SourceName}:{diagnostic.Span.Start.Line}:{diagnostic.Span.Start.Column}: {diagnostic.Code}: {diagnostic.Message}");
    return 1;
}
catch (Exception error) when (error is IOException or ArgumentException)
{
    Console.Error.WriteLine(error.Message);
    return 1;
}
return 0;
