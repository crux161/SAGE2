// SPDX-License-Identifier: Apache-2.0
// Roslyn Incremental Source Generator for SAGE2 M2.
// Emits AOT-safe, zero-reflection C11 ABI script & inspector registration code
// and compile-time diagnostics (SAGE2001, SAGE2002, SAGE2003).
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
    private static readonly DiagnosticDescriptor MustBePublicPartialNonGeneric = new(
        id: "SAGE2001",
        title: "Invalid [Sage2Script] declaration",
        messageFormat: "Type '{0}' marked with [Sage2Script] must be public, partial, and non-generic",
        category: "SAGE2.SourceGen",
        defaultSeverity: DiagnosticSeverity.Error,
        isEnabledByDefault: true);

    private static readonly DiagnosticDescriptor UnsupportedInspectType = new(
        id: "SAGE2002",
        title: "Unsupported [Sage2Inspect] member type",
        messageFormat: "Member '{0}' of type '{1}' is not supported by [Sage2Inspect]; use float, int, or bool",
        category: "SAGE2.SourceGen",
        defaultSeverity: DiagnosticSeverity.Error,
        isEnabledByDefault: true);

    private static readonly DiagnosticDescriptor InvalidInspectRange = new(
        id: "SAGE2003",
        title: "Invalid [Sage2Inspect] range",
        messageFormat: "Member '{0}' has [Sage2Inspect] Min ({1}) greater than Max ({2})",
        category: "SAGE2.SourceGen",
        defaultSeverity: DiagnosticSeverity.Error,
        isEnabledByDefault: true);

    private sealed record PropModel(
        string FieldName,
        string Label,
        uint PropType, // 0=float, 1=int, 2=bool
        float Min,
        float Max,
        float Step,
        float DefaultValue);

    private sealed record ScriptModel(
        string Namespace,
        string TypeName,
        string DisplayName,
        uint TypeId,
        ImmutableArray<PropModel> Props,
        ImmutableArray<Diagnostic> Diagnostics);

    public void Initialize(IncrementalGeneratorInitializationContext context)
    {
        var scripts = context.SyntaxProvider.ForAttributeWithMetadataName(
            fullyQualifiedMetadataName: "Sage2.Bindings.Sage2ScriptAttribute",
            predicate: static (node, _) => node is ClassDeclarationSyntax,
            transform: static (ctx, _) => ExtractScript(ctx));

        var collected = scripts.Collect();
        context.RegisterSourceOutput(collected, static (spc, list) => Emit(spc, list));
    }

    private static ScriptModel ExtractScript(GeneratorAttributeSyntaxContext ctx)
    {
        var classDecl = (ClassDeclarationSyntax)ctx.TargetNode;
        var symbol = (INamedTypeSymbol)ctx.TargetSymbol;
        var diags = ImmutableArray.CreateBuilder<Diagnostic>();

        bool isPublic = symbol.DeclaredAccessibility == Accessibility.Public;
        bool isPartial = classDecl.Modifiers.Any(static m => m.IsKind(SyntaxKind.PartialKeyword));
        bool isGeneric = symbol.IsGenericType;
        if (!isPublic || !isPartial || isGeneric)
        {
            diags.Add(Diagnostic.Create(MustBePublicPartialNonGeneric, classDecl.Identifier.GetLocation(), symbol.Name));
        }

        string displayName = symbol.Name;
        var scriptAttr = ctx.Attributes.FirstOrDefault();
        if (scriptAttr is { ConstructorArguments.Length: > 0 } &&
            scriptAttr.ConstructorArguments[0].Value is string s && !string.IsNullOrWhiteSpace(s))
        {
            displayName = s;
        }

        var props = ImmutableArray.CreateBuilder<PropModel>();
        foreach (var member in symbol.GetMembers())
        {
            if (member is not IFieldSymbol field) continue;
            var inspectAttr = field.GetAttributes().FirstOrDefault(
                static a => a.AttributeClass?.ToDisplayString() == "Sage2.Bindings.Sage2InspectAttribute");
            if (inspectAttr is null) continue;

            uint propType;
            switch (field.Type.SpecialType)
            {
                case SpecialType.System_Single: propType = 0; break;
                case SpecialType.System_Int32:  propType = 1; break;
                case SpecialType.System_Boolean: propType = 2; break;
                default:
                    diags.Add(Diagnostic.Create(
                        UnsupportedInspectType,
                        field.Locations.FirstOrDefault() ?? Location.None,
                        field.Name,
                        field.Type.ToDisplayString()));
                    continue;
            }

            string label = field.Name;
            if (inspectAttr.ConstructorArguments.Length > 0 &&
                inspectAttr.ConstructorArguments[0].Value is string lbl && !string.IsNullOrWhiteSpace(lbl))
            {
                label = lbl;
            }

            float min = -1000f, max = 1000f, step = 0.1f;
            foreach (var na in inspectAttr.NamedArguments)
            {
                if (na.Key == "Min" && na.Value.Value is float fmin) min = fmin;
                else if (na.Key == "Max" && na.Value.Value is float fmax) max = fmax;
                else if (na.Key == "Step" && na.Value.Value is float fstep) step = fstep;
            }

            if (min > max)
            {
                diags.Add(Diagnostic.Create(
                    InvalidInspectRange,
                    field.Locations.FirstOrDefault() ?? Location.None,
                    field.Name, min, max));
                continue;
            }

            float defVal = ExtractDefaultFloat(field, propType);
            props.Add(new PropModel(field.Name, label, propType, min, max, step > 0f ? step : 0.1f, defVal));
        }

        string ns = symbol.ContainingNamespace.IsGlobalNamespace ? "" : symbol.ContainingNamespace.ToDisplayString();
        uint typeId = Fnv1a32(string.IsNullOrEmpty(ns) ? symbol.Name : $"{ns}.{symbol.Name}");
        return new ScriptModel(ns, symbol.Name, displayName, typeId, props.ToImmutable(), diags.ToImmutable());
    }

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

    private static uint Fnv1a32(string text)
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

    private static void Emit(SourceProductionContext spc, ImmutableArray<ScriptModel> list)
    {
        foreach (var item in list)
        {
            foreach (var d in item.Diagnostics) spc.ReportDiagnostic(d);
        }

        var valid = list.Where(static s => s.Diagnostics.Length == 0)
                        .OrderBy(static s => s.DisplayName, StringComparer.Ordinal)
                        .ToImmutableArray();
        if (valid.IsEmpty) return;

        var sb = new StringBuilder();
        sb.AppendLine("// <auto-generated/>");
        sb.AppendLine("#nullable enable");
        sb.AppendLine("using Sage2.Bindings;");
        sb.AppendLine();

        foreach (var s in valid)
        {
            if (!string.IsNullOrEmpty(s.Namespace))
            {
                sb.AppendLine($"namespace {s.Namespace}");
                sb.AppendLine("{");
            }

            sb.AppendLine($"public partial class {s.TypeName}");
            sb.AppendLine("{");
            sb.AppendLine($"    public const uint GeneratedTypeId = 0x{s.TypeId:X8}u;");
            sb.AppendLine($"    public const uint GeneratedPropertyCount = {s.Props.Length}u;");
            sb.AppendLine();
            sb.AppendLine("    public unsafe int SyncFromEngine(Sage2GameplayApi* gp, ulong engine)");
            sb.AppendLine("    {");
            sb.AppendLine("        if (gp == null || gp->script_property_get_f32 == null) return Abi.Argument;");
            sb.AppendLine("        float val = 0f;");
            for (int i = 0; i < s.Props.Length; ++i)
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
            sb.AppendLine("        return Abi.Ok;");
            sb.AppendLine("    }");
            sb.AppendLine("}");
            if (!string.IsNullOrEmpty(s.Namespace))
            {
                sb.AppendLine("}");
            }
            sb.AppendLine();
        }

        string regNs = valid[0].Namespace;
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
            var s = valid[si];
            sb.AppendLine("        {");
            sb.AppendLine("            Sage2ScriptTypeDesc td = default;");
            sb.AppendLine($"            CopyAscii32(\"{Escape(s.DisplayName)}\"u8, td.name);");
            sb.AppendLine($"            td.type_id = 0x{s.TypeId:X8}u;");
            sb.AppendLine($"            td.property_count = {s.Props.Length}u;");
            if (s.Props.Length > 0)
            {
                sb.AppendLine($"            Sage2PropertyDesc* props = stackalloc Sage2PropertyDesc[{s.Props.Length}];");
                for (int pi = 0; pi < s.Props.Length; ++pi)
                {
                    var p = s.Props[pi];
                    sb.AppendLine($"            props[{pi}] = default;");
                    sb.AppendLine($"            CopyAscii32(\"{Escape(p.Label)}\"u8, props[{pi}].name);");
                    sb.AppendLine($"            props[{pi}].type = {p.PropType}u;");
                    sb.AppendLine($"            props[{pi}].property_index = {pi}u;");
                    sb.AppendLine($"            props[{pi}].min_value = {Fmt(p.Min)};");
                    sb.AppendLine($"            props[{pi}].max_value = {Fmt(p.Max)};");
                    sb.AppendLine($"            props[{pi}].step_value = {Fmt(p.Step)};");
                    sb.AppendLine($"            props[{pi}].default_value = {Fmt(p.DefaultValue)};");
                }
                sb.AppendLine($"            int r = gp->script_register_type(engine, &td, props, {s.Props.Length}u);");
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

        spc.AddSource("Sage2GeneratedRegistry.g.cs", sb.ToString());
    }

    private static string Escape(string s) => s.Replace("\\", "\\\\").Replace("\"", "\\\"");
}
