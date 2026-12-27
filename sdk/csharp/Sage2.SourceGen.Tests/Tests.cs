// SPDX-License-Identifier: Apache-2.0
using System.Collections.Immutable;
using System.Runtime.CompilerServices;
using Microsoft.CodeAnalysis;
using Microsoft.CodeAnalysis.CodeActions;
using Microsoft.CodeAnalysis.CodeFixes;
using Microsoft.CodeAnalysis.CSharp;
using Microsoft.CodeAnalysis.Diagnostics;
using Microsoft.CodeAnalysis.Text;
using Sage2.CodeFixes;

namespace Sage2.SourceGen.Tests;

internal static class Tests
{
    private sealed class MetadataFile(string text) : AdditionalText
    {
        public override string Path => "/project/.sage2/project.meta.json";
        public override SourceText GetText(CancellationToken cancel = default) => SourceText.From(text);
    }

    private static int failures;
    private static void Check(bool good, string what, [CallerLineNumber] int line = 0)
    {
        if (good) return;
        ++failures;
        Console.Error.WriteLine($"FAILED line {line}: {what}");
    }

    private static readonly CSharpParseOptions Parse = new(LanguageVersion.CSharp14);
    private static readonly CSharpCompilationOptions Options = new(OutputKind.DynamicallyLinkedLibrary, allowUnsafe: true, nullableContextOptions: NullableContextOptions.Enable);
    private static readonly ImmutableArray<MetadataReference> References =
        [.. ((string)AppContext.GetData("TRUSTED_PLATFORM_ASSEMBLIES")!).Split(Path.PathSeparator)
            .Where(static p => Path.GetFileName(p) is var f && (f.StartsWith("System.") || f is "netstandard.dll" or "mscorlib.dll" || f == "Sage2.Bindings.dll"))
            .Select(static p => MetadataReference.CreateFromFile(p))];
    private const string Usings = "global using System; global using System.IO; global using System.Linq; global using System.Collections.Generic;";

    private const string Metadata = """
        { "schemaVersion": 1,
          "assets": [
            { "id": "Tree/Material/Bark", "guid": "0x00000000abc00001", "type": "Material", "path": "Assets/Tree" },
            { "id": "Tree/Mesh/Leaves", "guid": "0x00000000abc00003", "type": "Mesh", "path": "Assets/Tree" } ],
          "scenes": [ { "id": "Main", "path": "Scenes/Main.sage2scene" }, { "id": "Cave", "path": "Scenes/Cave.sage2scene" } ],
          "inputActions": [ { "id": "Jump", "button": 1 } ],
          "biomes": [ { "id": "Coast", "index": 0 } ] }
        """;

    private static CSharpCompilation Compile(params string[] sources) => CSharpCompilation.Create("Game",
        sources.Append(Usings).Select(static (s, i) => CSharpSyntaxTree.ParseText(s, Parse, $"/project/Scripts/File{i}.cs")), References, Options);
    private static GeneratorDriver Driver(string? metadata) => CSharpGeneratorDriver.Create(
        [new ScriptRegistrationGenerator().AsSourceGenerator(), new ProjectMetadataGenerator().AsSourceGenerator()],
        metadata is null ? [] : [new MetadataFile(metadata)], Parse, null, new GeneratorDriverOptions(IncrementalGeneratorOutputKind.None, trackIncrementalGeneratorSteps: true));
    private static Dictionary<string, string> Outputs(GeneratorDriver driver) =>
        driver.GetRunResult().Results.SelectMany(static r => r.GeneratedSources).ToDictionary(static s => s.HintName, static s => s.SourceText.ToString());

    private static ImmutableArray<Diagnostic> Diagnose(CSharpCompilation compilation, string? metadata)
    {
        Driver(metadata).RunGeneratorsAndUpdateCompilation(compilation, out var complete, out var generator);
        Check(generator.IsEmpty, "the generators report nothing themselves: " + string.Join("; ", generator));
        AdditionalText[] files = metadata is null ? [] : [new MetadataFile(metadata)];
        return complete.WithAnalyzers([new ScriptAnalyzer()], new AnalyzerOptions([.. files])).GetAllDiagnosticsAsync().GetAwaiter().GetResult()
            .Where(static d => d.Severity >= DiagnosticSeverity.Warning).ToImmutableArray();
    }

    // {|ID:text|} marks where ID must be reported. Every other warning or error is a failure.
    private static void Reports(string marked, string? metadata = Metadata, [CallerLineNumber] int line = 0)
    {
        var (source, expected) = Unmark(marked);
        var found = Diagnose(Compile(source), metadata);
        var actual = found.Select(static d => (d.Id, d.Location.SourceSpan)).OrderBy(static d => d.SourceSpan.Start).ToList();
        Check(actual.SequenceEqual(expected), $"expected [{string.Join(", ", expected)}], found\n  {string.Join("\n  ", found)}", line);
    }
    private static (string Source, List<(string Id, TextSpan Span)> Expected) Unmark(string marked)
    {
        var expected = new List<(string, TextSpan)>();
        for (int start; (start = marked.IndexOf("{|", StringComparison.Ordinal)) >= 0;)
        {
            int colon = marked.IndexOf(':', start), end = marked.IndexOf("|}", start, StringComparison.Ordinal);
            string id = marked[(start + 2)..colon], text = marked[(colon + 1)..end];
            expected.Add((id, new TextSpan(start, text.Length)));
            marked = marked[..start] + text + marked[(end + 2)..];
        }
        return (marked, expected);
    }

    // Applies the quick fix with this title to the one reported problem, then expects exactly this text and no problem.
    private static void Fixes(string marked, string title, string expected, string? metadata = Metadata, [CallerLineNumber] int line = 0)
    {
        var (source, places) = Unmark(marked);
        var found = Diagnose(Compile(source), metadata).Where(d => d.Id == places[0].Id && d.Location.SourceSpan == places[0].Span).ToList();
        Check(found.Count == 1, $"one {places[0].Id} to fix, found {found.Count}", line);
        if (found.Count != 1) return;
        var actions = Offers(source, found[0], metadata);
        var action = actions.FirstOrDefault(a => a.Title == title);
        Check(action is not null, $"no fix '{title}' in [{string.Join(", ", actions.Select(static a => a.Title))}]", line);
        if (action is null) return;
        var change = action.GetOperationsAsync(CancellationToken.None).GetAwaiter().GetResult().OfType<ApplyChangesOperation>().Single();
        string text = change.ChangedSolution.Projects.Single().Documents.First().GetTextAsync().GetAwaiter().GetResult().ToString();
        Check(text == expected, $"the fixed text is\n{text}", line);
        Reports(expected, metadata, line);
    }
    private static List<CodeAction> Offers(string source, Diagnostic diagnostic, string? metadata)
    {
        using var workspace = new AdhocWorkspace();
        var project = workspace.AddProject(ProjectInfo.Create(ProjectId.CreateNewId(), VersionStamp.Default, "Game", "Game", LanguageNames.CSharp,
            compilationOptions: Options, parseOptions: Parse, metadataReferences: References));
        var document = project.AddDocument("File0.cs", source);
        project = document.Project.AddDocument("Usings.cs", Usings).Project;
        foreach (var (name, text) in Outputs(Driver(metadata).RunGenerators(Compile(source)))) project = project.AddDocument(name, text).Project;
        var actions = new List<CodeAction>();
        var placed = Diagnostic.Create(diagnostic.Descriptor, Location.Create(document.GetSyntaxTreeAsync().GetAwaiter().GetResult()!, diagnostic.Location.SourceSpan), diagnostic.Properties);
        new ScriptCodeFixes().RegisterCodeFixesAsync(new CodeFixContext(project.GetDocument(document.Id)!, placed, (a, _) => actions.Add(a), CancellationToken.None)).GetAwaiter().GetResult();
        return actions;
    }

    // A script class with these members.
    private static string Script(string members) => $$"""
        using Sage2.Bindings;
        [Sage2Script("S")]
        public sealed unsafe partial class S
        {
        {{members}}
        }

        """;

    public static int Run(string template)
    {
        // An editor brings its own copies of everything but the runtime. It refuses a request for a newer version.
        var needs = typeof(ScriptCodeFixes).Assembly.GetReferencedAssemblies().Select(static a => a.Name!);
        Check(!needs.Any(static n => n.StartsWith("System.Composition", StringComparison.Ordinal)), "quick fixes need nothing that editors have in another version");
        Constants();
        Incremental();
        Script2001To2003();
        References2004();
        Reflection2005();
        Input2006();
        Renaming();
        Damaged();
        // The code every new project starts with.
        string[] sources = [.. Directory.GetFiles(template, "*.cs").Order(StringComparer.Ordinal).Select(File.ReadAllText)];
        Check(sources.Length == 2, "the starter scripts");
        var starter = Diagnose(Compile(sources), Metadata);
        Check(starter.IsEmpty, "the starter project has no problems: " + string.Join("; ", starter));
        if (failures == 0) Console.WriteLine("PASS generators, SAGE2001 to SAGE2006, quick fixes, renaming, caching and damaged metadata");
        return failures == 0 ? 0 : 1;
    }

    private static void Constants()
    {
        const string awkward = """
            { "schemaVersion": 1,
              "assets": [
                { "id": "A/Mesh/x y", "guid": "0x0000000000000001", "type": "Mesh", "path": "Assets/A" },
                { "id": "A/Mesh/x_y", "guid": "0x0000000000000002", "type": "Mesh", "path": "Assets/A" },
                { "id": "Bäume <&>/Mesh/松", "guid": "0xffffffffffffffff", "type": "Mesh", "path": "Assets/B\u2028\n*/" } ],
              "scenes": [
                { "id": "class", "path": "Scenes/class.sage2scene" }, { "id": "3D", "path": "Scenes/\"q\"\\.sage2scene" },
                { "id": "Sage2Scenes", "path": "s" }, { "id": "Equals", "path": "e" } ],
              "inputActions": [], "biomes": [] }
            """;
        const string use = """
            static class Use {
                public const ulong A = Sage2Assets.A_Mesh_x_y_@1 + Sage2Assets.A_Mesh_x_y_@2, B = Sage2Assets.Bäume_____Mesh_松;
                public const string S = Sage2Scenes.@class + Sage2Scenes._3D + Sage2Scenes.Sage2Scenes_ + Sage2Scenes.Equals;
            }
            """;
        static string hash(string id) { uint h = 2166136261; foreach (char c in id) { h ^= (byte)c; h *= 16777619; } return h.ToString("x8"); }
        string source = use.Replace("@1", hash("A/Mesh/x y")).Replace("@2", hash("A/Mesh/x_y"));
        var problems = Diagnose(Compile(source), awkward);
        Check(problems.IsEmpty, "awkward names compile: " + string.Join("; ", problems));

        string first = Outputs(Driver(Metadata).RunGenerators(Compile("")))["Sage2ProjectMeta.g.cs"];
        Check(first == Outputs(Driver(Metadata).RunGenerators(Compile("class Other;")))["Sage2ProjectMeta.g.cs"], "equal input gives equal output");
        Check(!first.Contains('\r') && first.Contains("public const ulong Tree_Mesh_Leaves = 0x00000000ABC00003ul;") &&
              first.Contains("public const string Main = \"Scenes/Main.sage2scene\";") && first.Contains("public const uint Jump = 1u;") &&
              first.Contains("public const uint Coast = 0u;"), first);
        Check(!Outputs(Driver(null).RunGenerators(Compile(""))).ContainsKey("Sage2ProjectMeta.g.cs"), "no metadata, no constants");
    }

    private static void Incremental()
    {
        string script = Script("    [Sage2Inspect(\"Speed\")] public float Speed = 2f;\n    [Sage2AssetRef(\"Tree/Mesh/Leaves\")] public ulong Leaves;");
        var compilation = Compile(script, "class Other { }");
        var driver = Driver(Metadata).RunGenerators(compilation);
        var before = Outputs(driver);
        Check(before.Count == 2 && before["Sage2GeneratedRegistry.g.cs"].Contains("Leaves = 0x00000000ABC00003ul;"), "two files, and the reference is filled in");

        static List<string> repeated(GeneratorDriver d) => [.. d.GetRunResult().Results.SelectMany(static r => r.TrackedOutputSteps).SelectMany(static p => p.Value)
            .SelectMany(static s => s.Outputs).Where(static o => o.Reason is not (IncrementalStepRunReason.Cached or IncrementalStepRunReason.Unchanged)).Select(static o => o.Reason.ToString())];
        CSharpCompilation edit(int file, string text) => compilation.ReplaceSyntaxTree(compilation.SyntaxTrees[file],
            CSharpSyntaxTree.ParseText(text, Parse, compilation.SyntaxTrees[file].FilePath));

        Check(repeated(driver.RunGenerators(edit(1, "class Other { int x; }"))).Count == 0, "an edit in another file repeats nothing");
        Check(repeated(driver.RunGenerators(edit(0, "// A comment moves every line.\n" + script.Replace("Speed = 2f;", "Speed = 2f; int Twice() => (int)Speed * 2;")))).Count == 0,
            "an edit in the script that keeps its fields repeats nothing");
        Check(repeated(driver.RunGenerators(edit(0, script.Replace("2f", "3f")))).Count == 1, "a new default repeats the registry only");

        // An asset that no field refers to: the constants change, the registry does not.
        var more = driver.ReplaceAdditionalTexts([new MetadataFile(Metadata.Replace("\"scenes\": [", "\"scenes\": [ { \"id\": \"New\", \"path\": \"n\" },"))]).RunGenerators(compilation);
        Check(repeated(more).Count == 1 && Outputs(more)["Sage2ProjectMeta.g.cs"] != before["Sage2ProjectMeta.g.cs"], "a new scene repeats the constants only");
        // Written again with the same contents.
        Check(repeated(driver.ReplaceAdditionalTexts([new MetadataFile(Metadata + "\n")]).RunGenerators(compilation)).Count == 0, "equal metadata repeats nothing");
    }

    private static void Script2001To2003()
    {
        Reports(Script("    [Sage2Inspect(\"A\", Min = 0f, Max = 5f)] public float A = 1f;\n    [Sage2Inspect(\"B\")] public int B;\n    [Sage2Inspect(\"C\")] public bool C;"));
        Reports("using Sage2.Bindings;\n[Sage2Script(\"A\")] public class {|SAGE2001:A|} { }\n[Sage2Script(\"B\")] internal partial class {|SAGE2001:B|} { }\n[Sage2Script(\"C\")] public partial class {|SAGE2001:C|}<T> { }");
        Reports(Script("    [Sage2Inspect(\"A\")] public string {|SAGE2002:A|} = \"\";\n    [Sage2Inspect(\"B\")] public float {|SAGE2002:B|} { get; set; }"));
        Reports(Script("    [Sage2Inspect(\"A\", Min = 5f, Max = 1f)] public float {|SAGE2003:A|};\n    [Sage2Inspect(\"B\", Min = 2000f)] public float {|SAGE2003:B|};"));

        const string make = "Make the class public and partial";
        Fixes("using Sage2.Bindings;\n\n// Moves the ball.\n[Sage2Script(\"A\")]\npublic class {|SAGE2001:A|}\n{\n}\n", make,
              "using Sage2.Bindings;\n\n// Moves the ball.\n[Sage2Script(\"A\")]\npublic partial class A\n{\n}\n");
        Fixes("using Sage2.Bindings;\n[Sage2Script(\"A\")]\nclass {|SAGE2001:A|} { }\n", make, "using Sage2.Bindings;\n[Sage2Script(\"A\")]\npublic partial class A { }\n");
        Fixes("using Sage2.Bindings;\n[Sage2Script(\"A\")]\n// Why.\ninternal sealed unsafe class {|SAGE2001:A|} { }\n", make,
              "using Sage2.Bindings;\n[Sage2Script(\"A\")]\n// Why.\npublic sealed unsafe partial class A { }\n");
        Fixes(Script("    [Sage2Inspect(\"A\", Min = 5f, Max = 1f /* m */, Step = 2f)]\n    public float {|SAGE2003:A|};"), "Swap Min and Max",
              Script("    [Sage2Inspect(\"A\", Min = 1f, Max = 5f /* m */, Step = 2f)]\n    public float A;"));
        // No fix is offered where none is right.
        foreach (string source in new[] { "using Sage2.Bindings;\n[Sage2Script(\"C\")] public partial class C<T> { }", Script("    [Sage2Inspect(\"B\", Min = 2000f)] public float B;") })
            Check(Offers(source, Diagnose(Compile(source), Metadata).Single(), Metadata).Count == 0, "no fix for " + source);
    }

    private static void References2004()
    {
        Reports(Script("    [Sage2AssetRef(\"Tree/Mesh/Leaves\")] public ulong Leaves;\n    [Sage2SceneRef(\"Cave\")] public string Next = \"\";"));
        Reports(Script("    [Sage2AssetRef({|SAGE2004:\"Tree/Mesh/Leafs\"|})] public ulong A;\n    [Sage2SceneRef({|SAGE2004:\"Tree/Mesh/Leaves\"|})] public string B = \"\";"));
        Reports(Script("    [Sage2AssetRef({|SAGE2004:\"Tree/Mesh/Leaves\"|})] public ulong A;"), metadata: null);
        Reports(Script("    [Sage2AssetRef(\"Tree/Mesh/Leaves\")] public int {|SAGE2002:A|};\n    [Sage2SceneRef(\"Main\")] public readonly string {|SAGE2002:B|} = \"\";"));
        Reports("using Sage2.Bindings;\npublic class Plain { [Sage2AssetRef(\"Tree/Mesh/Leaves\")] public ulong {|SAGE2002:A|}; }");
        Fixes(Script("    [Sage2AssetRef({|SAGE2004:\"tree/mesh/leafs\"|} /* here */)] public ulong A;"), "Change to 'Tree/Mesh/Leaves'",
              Script("    [Sage2AssetRef(\"Tree/Mesh/Leaves\" /* here */)] public ulong A;"));
        Fixes(Script("    [Sage2SceneRef({|SAGE2004:\"Cav\"|})] public string A = \"\";"), "Change to 'Cave'", Script("    [Sage2SceneRef(\"Cave\")] public string A = \"\";"));
    }

    private static void Reflection2005()
    {
        Reports(Script("""
                static string Fine(object o) => o.GetType().Name + typeof(S).FullName + (o.GetType() == typeof(string));
                static object? A(Type t) => {|SAGE2005:t.GetMethod("Run")|};
                static object? B() => {|SAGE2005:Activator.CreateInstance<S>()|};
                static object C(dynamic d) => {|SAGE2005:d.Run()|};
                static int D(Type t) => {|SAGE2005:t.Assembly|}.GetHashCode();
            """));
        Reports("[assembly: System.Reflection.AssemblyMetadata(\"a\", \"b\")]");
        Reports(Script("""
            #pragma warning disable SAGE2005 // Only while developing.
                static object? A(Type t) => t.GetMethod("Run");
            #pragma warning restore SAGE2005
            """));
    }

    private static void Input2006()
    {
        const string native = "    [System.Runtime.InteropServices.DllImport(\"user32\")] static extern short GetAsyncKeyState(int k);\n    [System.Runtime.InteropServices.DllImport(\"m\")] static extern double cbrt(double x);\n";
        Reports(Script(native + """
                public int FixedUpdate(Sage2GameplayApi* gp, ulong engine)
                {
                    Sage2InputState input;
                    _ = gp->input_get(engine, &input);
                    _ = cbrt(2);
                    if ({|SAGE2006:Console.KeyAvailable|}) return 1;
                    if ({|SAGE2006:GetAsyncKeyState(32)|} != 0) return 2;
                    return {|SAGE2006:Help(3)|} + Harmless(2);
                }
                public void Update() => Console.ReadKey();
                static int Harmless(int n) => n > 0 ? Harmless(n - 1) : 0;
                static int Help(int n) => n > 0 ? Help(n - 1) : Deeper;
                static int Deeper { get { return Console.Read(); } }
            """));
        Reports("class NoScript { public void FixedUpdate() => Console.ReadKey(); }");
        Reports("using Sage2.Bindings;\n[assembly: Sage2Game(typeof(EntryPoint))]\nstatic class EntryPoint { static void FixedUpdate() => {|SAGE2006:Console.ReadKey()|}; }");
    }

    private static void Renaming()
    {
        const string source = """
            public static class Use
            {
                public static readonly ulong A = Sage2Assets.{|CS0117:Tree_Mesh_Leaves|};
                static ulong B() => Sage2Assets.{|CS0117:Tree_Mesh_Leaves|} + Sage2Assets.Tree_Material_Bark;
                static string C => Sage2Scenes.Cave;
            }
            """;
        string renamed = Metadata.Replace("Tree/Mesh/Leaves", "Tree/Mesh/Foliage_Leaves");
        Reports(Unmark(source).Source);
        Reports(source, renamed);
        string one = "static class Use { static ulong B() => Sage2Assets.{|CS0117:Tree_Mesh_Leaves|}; }";
        string near = Metadata.Replace("Tree/Mesh/Leaves", "Tree/Mesh/Leaves2");
        Fixes(one, "Change to 'Tree_Mesh_Leaves2'", "static class Use { static ulong B() => Sage2Assets.Tree_Mesh_Leaves2; }", near);
    }

    private static void Damaged()
    {
        foreach (string text in new[] { "", "[]", "{", "{}", Metadata.Replace(": 1,", ": 2,"), Metadata.Replace("0x00000000abc00001", "12"), Metadata.Replace("\"Main\"", "null"),
                     Metadata.Replace("\"button\": 1", "\"button\": -1") })
        {
            var found = Diagnose(Compile(Script("    [Sage2AssetRef(\"Tree/Mesh/Leaves\")] public ulong A;")), text);
            Check(found is [{ Id: "SAGE2004", Location.Kind: LocationKind.ExternalFile }], $"one SAGE2004 at the file for '{text}', found {string.Join("; ", found)}");
        }
        var random = new Random(3);
        var compilation = Compile("");
        for (int i = 0; i < 3000; ++i)
        {
            char[] text = Metadata.ToCharArray();
            for (int n = 0; n < 3; ++n) text[random.Next(text.Length)] = (char)random.Next(1, 256);
            foreach (var r in Driver(new string(text)).RunGenerators(compilation).GetRunResult().Results) Check(r.Exception is null, $"no crash: {r.Exception}");
        }
    }
}
