// SPDX-License-Identifier: Apache-2.0
// Writes the registration code of scripts and their inspector fields: no reflection, fit for Native AOT.
// Mistakes are reported by ScriptAnalyzer. A generator that reports them itself repeats its work after
// every edit, and editors offer no quick fix for them.
using System.Collections.Immutable;
using System.Globalization;
using System.Text;
using Microsoft.CodeAnalysis;
using Microsoft.CodeAnalysis.CSharp;
using Microsoft.CodeAnalysis.CSharp.Syntax;

namespace Sage2.SourceGen;

[Generator(LanguageNames.CSharp)]
public sealed class ScriptRegistrationGenerator : IIncrementalGenerator
{
    private sealed record PropModel(
        string FieldName,
        string Label,
        uint PropType, // 0=float, 1=int, 2=bool
        float Min,
        float Max,
        float Step,
        float DefaultValue);

    private sealed record RefModel(string FieldName, string Id, bool Asset);

    private sealed record ScriptModel(
        string Namespace,
        string TypeName,
        string DisplayName,
        uint TypeId,
        bool Valid,
        EquatableArray<PropModel> Props,
        EquatableArray<RefModel> Refs);

    public void Initialize(IncrementalGeneratorInitializationContext context)
    {
        var scripts = context.SyntaxProvider.ForAttributeWithMetadataName(
            fullyQualifiedMetadataName: ScriptRules.Script,
            predicate: static (node, _) => node is ClassDeclarationSyntax,
            transform: static (ctx, _) => ExtractScript((INamedTypeSymbol)ctx.TargetSymbol, ctx.Attributes[0])).WithTrackingName("Scripts");
        var metadata = context.AdditionalTextsProvider.Where(ProjectMetadata.IsMetadata)
            .Select(static (file, cancel) => ProjectMetadata.Parse(file.GetText(cancel), out _)).Collect();
        // Only what the scripts refer to, so other changes to the metadata do not touch this output.
        var resolved = scripts.Combine(metadata).Select(static (pair, _) => (Script: pair.Left, Values: Resolve(pair.Left, pair.Right)))
            .WithTrackingName("Resolved");
        context.RegisterSourceOutput(resolved.Collect(), static (output, list) => Emit(output, list));
    }

    // One assignment for each [Sage2AssetRef] and [Sage2SceneRef] field whose target exists.
    private static EquatableArray<string> Resolve(ScriptModel script, ImmutableArray<ProjectMetadata?> metadata)
    {
        var known = metadata.FirstOrDefault(static m => m is not null);
        var lines = ImmutableArray.CreateBuilder<string>();
        if (known is null) return default;
        foreach (var r in script.Refs)
        {
            if (r.Asset && known.Assets.FirstOrDefault(a => a.Id == r.Id) is { } asset) lines.Add($"{r.FieldName} = 0x{asset.Guid:X16}ul;");
            if (!r.Asset && known.Scenes.FirstOrDefault(s => s.Id == r.Id) is { } scene) lines.Add($"{r.FieldName} = {Literal(scene.Path)};");
        }
        return new(lines.ToImmutable());
    }

    private static ScriptModel ExtractScript(INamedTypeSymbol symbol, AttributeData script)
    {
        var props = ImmutableArray.CreateBuilder<PropModel>();
        var refs = ImmutableArray.CreateBuilder<RefModel>();
        foreach (var field in symbol.GetMembers().OfType<IFieldSymbol>())
        {
            string name = Name(field.Name);
            foreach (bool asset in (ReadOnlySpan<bool>)[true, false])
                if (ScriptRules.Find(field, asset ? ScriptRules.AssetRef : ScriptRules.SceneRef) is { } reference &&
                    ScriptRules.ValidReference(field, asset) && ScriptRules.Argument(reference) is { } id)
                    refs.Add(new(name, id, asset));
            if (ScriptRules.Find(field, ScriptRules.Inspect) is not { } inspect || ScriptRules.InspectKind(field) is not { } kind) continue;
            var (min, max, step) = ScriptRules.Range(inspect);
            if (min > max) continue;
            string label = ScriptRules.Argument(inspect) is { } text && !string.IsNullOrWhiteSpace(text) ? text : field.Name;
            props.Add(new(name, label, kind, min, max, step, ExtractDefaultFloat(field, kind)));
        }
        string ns = symbol.ContainingNamespace.IsGlobalNamespace ? "" : symbol.ContainingNamespace.ToDisplayString();
        string display = ScriptRules.Argument(script) is { } shown && !string.IsNullOrWhiteSpace(shown) ? shown : symbol.Name;
        uint typeId = Fnv1a32(string.IsNullOrEmpty(ns) ? symbol.Name : $"{ns}.{symbol.Name}");
        return new(ns, symbol.Name, display, typeId, ScriptRules.ValidClass(symbol), new(props.ToImmutable()), new(refs.ToImmutable()));
    }
    private static string Name(string identifier) => SyntaxFacts.GetKeywordKind(identifier) != SyntaxKind.None ? "@" + identifier : identifier;

    private static float ExtractDefaultFloat(IFieldSymbol field, uint propType)
    {
        var syntaxRef = field.DeclaringSyntaxReferences.FirstOrDefault();
        if (syntaxRef?.GetSyntax() is VariableDeclaratorSyntax { Initializer.Value: ExpressionSyntax init })
        {
            string raw = init.ToString().Trim().TrimEnd('f', 'F');
            if (propType == 2) return raw == "true" ? 1f : 0f;
            if (float.TryParse(raw, NumberStyles.Float, CultureInfo.InvariantCulture, out float parsed))
                return parsed;
        }
        return 0f;
    }

    internal static uint Fnv1a32(string text)
    {
        uint h = 2166136261u;
        foreach (char c in text)
        {
            h ^= (byte)c;
            h *= 16777619u;
        }
        return h == 0 ? 1u : h;
    }

    private static string Fmt(float v) => v.ToString("R", CultureInfo.InvariantCulture) + "f";

    private static void Emit(SourceProductionContext spc, ImmutableArray<(ScriptModel Script, EquatableArray<string> Values)> list)
    {
        if (list.IsEmpty) return;
        // An invalid class is left out, but the registry stays: otherwise one mistake would cause many errors.
        var valid = list.Where(static s => s.Script.Valid)
                        .OrderBy(static s => s.Script.DisplayName, StringComparer.Ordinal).ThenBy(static s => s.Script.TypeId)
                        .ToImmutableArray();

        var sb = new StringBuilder();
        sb.AppendLine("// <auto-generated/>");
        sb.AppendLine("#nullable enable");
        sb.AppendLine("using Sage2.Bindings;");
        sb.AppendLine();

        foreach (var (s, values) in valid)
        {
            if (!string.IsNullOrEmpty(s.Namespace))
            {
                sb.AppendLine($"namespace {s.Namespace}");
                sb.AppendLine("{");
            }

            sb.AppendLine($"public partial class {s.TypeName}");
            sb.AppendLine("{");
            sb.AppendLine($"    public const uint GeneratedTypeId = 0x{s.TypeId:X8}u;");
            sb.AppendLine($"    public const uint GeneratedPropertyCount = {s.Props.Count}u;");
            sb.AppendLine();
            sb.AppendLine("    public unsafe int SyncFromEngine(Sage2GameplayApi* gp, ulong engine)");
            sb.AppendLine("    {");
            sb.AppendLine("        if (gp == null || gp->script_property_get_f32 == null) return Abi.Argument;");
            if (s.Props.Count > 0) sb.AppendLine("        float val = 0f;");
            for (int i = 0; i < s.Props.Count; ++i)
            {
                var p = s.Props[i];
                sb.AppendLine($"        if (gp->script_property_get_f32(engine, GeneratedTypeId, {i}u, &val) == Abi.Ok)");
                if (p.PropType == 0)
                    sb.AppendLine($"            {p.FieldName} = val;");
                else if (p.PropType == 1)
                    sb.AppendLine($"            {p.FieldName} = (int)val;");
                else
                    sb.AppendLine($"            {p.FieldName} = val != 0f;");
            }
            foreach (string line in values) sb.AppendLine("        " + line);
            sb.AppendLine("        return Abi.Ok;");
            sb.AppendLine("    }");
            sb.AppendLine("}");
            if (!string.IsNullOrEmpty(s.Namespace))
            {
                sb.AppendLine("}");
            }
            sb.AppendLine();
        }

        string regNs = (valid.IsEmpty ? list[0] : valid[0]).Script.Namespace;
        if (!string.IsNullOrEmpty(regNs))
        {
            sb.AppendLine($"namespace {regNs}");
            sb.AppendLine("{");
        }
        sb.AppendLine("public static unsafe class Sage2GeneratedRegistry");
        sb.AppendLine("{");
        sb.AppendLine($"    public const uint ScriptTypeCount = {valid.Length}u;");
        sb.AppendLine();
        sb.AppendLine("    private static void CopyAscii32(ReadOnlySpan<byte> src, byte* dst)");
        sb.AppendLine("    {");
        sb.AppendLine("        int n = src.Length < 31 ? src.Length : 31;");
        sb.AppendLine("        for (int i = 0; i < n; ++i) dst[i] = src[i];");
        sb.AppendLine("        for (int i = n; i < 32; ++i) dst[i] = 0;");
        sb.AppendLine("    }");
        sb.AppendLine();
        sb.AppendLine("    public static int RegisterAll(Sage2GameplayApi* gp, ulong engine)");
        sb.AppendLine("    {");
        sb.AppendLine("        if (gp == null || gp->script_register_type == null) return Abi.Argument;");
        for (int si = 0; si < valid.Length; ++si)
        {
            var s = valid[si].Script;
            sb.AppendLine("        {");
            sb.AppendLine("            Sage2ScriptTypeDesc td = default;");
            sb.AppendLine($"            CopyAscii32({Literal(s.DisplayName)}u8, td.name);");
            sb.AppendLine($"            td.type_id = 0x{s.TypeId:X8}u;");
            sb.AppendLine($"            td.property_count = {s.Props.Count}u;");
            if (s.Props.Count > 0)
            {
                sb.AppendLine($"            Sage2PropertyDesc* props = stackalloc Sage2PropertyDesc[{s.Props.Count}];");
                for (int pi = 0; pi < s.Props.Count; ++pi)
                {
                    var p = s.Props[pi];
                    sb.AppendLine($"            props[{pi}] = default;");
                    sb.AppendLine($"            CopyAscii32({Literal(p.Label)}u8, props[{pi}].name);");
                    sb.AppendLine($"            props[{pi}].type = {p.PropType}u;");
                    sb.AppendLine($"            props[{pi}].property_index = {pi}u;");
                    sb.AppendLine($"            props[{pi}].min_value = {Fmt(p.Min)};");
                    sb.AppendLine($"            props[{pi}].max_value = {Fmt(p.Max)};");
                    sb.AppendLine($"            props[{pi}].step_value = {Fmt(p.Step)};");
                    sb.AppendLine($"            props[{pi}].default_value = {Fmt(p.DefaultValue)};");
                }
                sb.AppendLine($"            int r = gp->script_register_type(engine, &td, props, {s.Props.Count}u);");
            }
            else
            {
                sb.AppendLine("            int r = gp->script_register_type(engine, &td, null, 0u);");
            }
            sb.AppendLine("            if (r != Abi.Ok) return r;");
            sb.AppendLine("        }");
        }
        sb.AppendLine("        return Abi.Ok;");
        sb.AppendLine("    }");
        sb.AppendLine("}");
        if (!string.IsNullOrEmpty(regNs))
        {
            sb.AppendLine("}");
        }

        spc.AddSource("Sage2GeneratedRegistry.g.cs", sb.ToString().ReplaceLineEndings("\n"));
    }

    private static string Literal(string text) => SymbolDisplay.FormatLiteral(text, quote: true);
}
