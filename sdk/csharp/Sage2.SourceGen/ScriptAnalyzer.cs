// SPDX-License-Identifier: Apache-2.0
using System.Collections.Immutable;
using Microsoft.CodeAnalysis;
using Microsoft.CodeAnalysis.CSharp.Syntax;
using Microsoft.CodeAnalysis.Diagnostics;
using Microsoft.CodeAnalysis.Operations;

namespace Sage2.SourceGen;

/// <summary>SAGE2001 to SAGE2006, both in builds and while typing.</summary>
[DiagnosticAnalyzer(LanguageNames.CSharp)]
public sealed class ScriptAnalyzer : DiagnosticAnalyzer
{
    public override ImmutableArray<DiagnosticDescriptor> SupportedDiagnostics { get; } =
        [Diagnostics.BadScriptClass, Diagnostics.BadInspectType, Diagnostics.BadReferenceType, Diagnostics.BadInspectRange,
         Diagnostics.UnknownReference, Diagnostics.BadMetadata, Diagnostics.Reflection, Diagnostics.DirectInput];

    public override void Initialize(AnalysisContext context)
    {
        context.EnableConcurrentExecution();
        context.ConfigureGeneratedCodeAnalysis(GeneratedCodeAnalysisFlags.None);
        context.RegisterAdditionalFileAction(static c =>
        {
            if (ProjectMetadata.IsMetadata(c.AdditionalFile) && ProjectMetadata.Parse(c.AdditionalFile.GetText(c.CancellationToken), out string error) is null)
                c.ReportDiagnostic(Diagnostic.Create(Diagnostics.BadMetadata, Location.Create(c.AdditionalFile.Path, default, default), error));
        });
        context.RegisterCompilationStartAction(static start =>
        {
            var metadata = new Lazy<ProjectMetadata?>(() => start.Options.AdditionalFiles.Where(ProjectMetadata.IsMetadata)
                .Select(static f => ProjectMetadata.Parse(f.GetText(), out _)).FirstOrDefault(static m => m is not null));
            bool damaged() => start.Options.AdditionalFiles.Any(ProjectMetadata.IsMetadata) && metadata.Value is null;

            start.RegisterSymbolAction(static c => CheckClass(c, (INamedTypeSymbol)c.Symbol), SymbolKind.NamedType);
            start.RegisterSymbolAction(static c => CheckInspect(c), SymbolKind.Field, SymbolKind.Property);
            start.RegisterSymbolAction(c => CheckReferences(c, metadata.Value, damaged()), SymbolKind.Field);
        });
        context.RegisterOperationAction(static c => CheckReflection(c), OperationKind.Invocation, OperationKind.MethodReference,
            OperationKind.PropertyReference, OperationKind.ObjectCreation, OperationKind.DynamicInvocation,
            OperationKind.DynamicMemberReference, OperationKind.DynamicIndexerAccess, OperationKind.DynamicObjectCreation);
        context.RegisterOperationBlockAction(static c => CheckInput(c));
    }

    private static Location Place(ISymbol symbol) => symbol.Locations.FirstOrDefault() ?? Location.None;

    private static void CheckClass(SymbolAnalysisContext c, INamedTypeSymbol type)
    {
        if (ScriptRules.Find(type, ScriptRules.Script) is not null && !ScriptRules.ValidClass(type))
            c.ReportDiagnostic(Diagnostic.Create(Diagnostics.BadScriptClass, Place(type), type.Name));
    }

    private static void CheckInspect(SymbolAnalysisContext c)
    {
        if (ScriptRules.Find(c.Symbol, ScriptRules.Inspect) is not { } inspect) return;
        if (ScriptRules.InspectKind(c.Symbol) is null)
        {
            var type = c.Symbol is IFieldSymbol field ? field.Type : ((IPropertySymbol)c.Symbol).Type;
            string kind = type.ToDisplayString() + (c.Symbol is IPropertySymbol ? " { get; }" : "");
            c.ReportDiagnostic(Diagnostic.Create(Diagnostics.BadInspectType, Place(c.Symbol), c.Symbol.Name, kind));
        }
        else if (ScriptRules.Range(inspect) is var (min, max, _) && min > max)
            c.ReportDiagnostic(Diagnostic.Create(Diagnostics.BadInspectRange, Place(c.Symbol), c.Symbol.Name, min, max));
    }

    private static void CheckReferences(SymbolAnalysisContext c, ProjectMetadata? metadata, bool damaged)
    {
        foreach (bool asset in (ReadOnlySpan<bool>)[true, false])
        {
            if (ScriptRules.Find(c.Symbol, asset ? ScriptRules.AssetRef : ScriptRules.SceneRef) is not { } reference) continue;
            if (!ScriptRules.ValidReference(c.Symbol, asset))
                c.ReportDiagnostic(Diagnostic.Create(Diagnostics.BadReferenceType, Place(c.Symbol), c.Symbol.Name,
                    asset ? "Sage2AssetRef" : "Sage2SceneRef", asset ? "ulong" : "string"));
            // A damaged list is reported once, not again for every use.
            if (damaged || ScriptRules.Argument(reference) is not { } id) continue;
            string[] known = metadata is null ? [] : asset ? [.. metadata.Assets.Select(static a => a.Id)] : [.. metadata.Scenes.Select(static s => s.Id)];
            if (known.Contains(id)) continue;
            string[] nearest = Nearest.Find(id, known);
            string hint = metadata is null ? ": .sage2/project.meta.json is missing. Open the project in SAGE·Lab or run 'sage2_cli meta'"
                : nearest.Length > 0 ? $". Did you mean '{nearest[0]}'?" : "";
            var syntax = reference.ApplicationSyntaxReference?.GetSyntax(c.CancellationToken) as AttributeSyntax;
            c.ReportDiagnostic(Diagnostic.Create(Diagnostics.UnknownReference,
                syntax?.ArgumentList?.Arguments.FirstOrDefault()?.Expression.GetLocation() ?? Place(c.Symbol),
                ImmutableDictionary<string, string?>.Empty.Add(Diagnostics.Suggestions, string.Join('\n', nearest)),
                asset ? "asset" : "scene", id, hint));
        }
    }

    // The .NET analyzers (IL2xxx, IL3xxx) report calls that Native AOT cannot compile. This adds lookups by name
    // that do compile, but fail in the shipped game once the trimmer has removed what they look for.
    private static void CheckReflection(OperationAnalysisContext c)
    {
        string? found = c.Operation switch
        {
            IInvocationOperation o => Reflects(o.TargetMethod),
            IMethodReferenceOperation o => Reflects(o.Method),
            IPropertyReferenceOperation o => Reflects(o.Property),
            IObjectCreationOperation { Constructor: { } constructor } => Reflects(constructor),
            // The call d.Run() holds the member d.Run: one report is enough.
            _ => c.Operation.Parent is IDynamicInvocationOperation ? null : "dynamic"
        };
        if (found is not null) c.ReportDiagnostic(Diagnostic.Create(Diagnostics.Reflection, c.Operation.Syntax.GetLocation(), found));
    }
    private static string? Reflects(ISymbol member)
    {
        if (member.ContainingType is not { } type) return null;
        string name = type.ToDisplayString(), space = type.ContainingNamespace?.ToDisplayString() ?? "";
        bool reflection = name is "System.Type" or "System.Activator" or "System.AppDomain" || space == "System.Runtime.Loader" ||
            space == "System.Reflection" || space.StartsWith("System.Reflection.", StringComparison.Ordinal) || space == "System.Linq.Expressions";
        // Comparing types and printing their names is safe. Attributes such as [assembly: AssemblyTitle] are only data.
        if (!reflection || member.Name is "Name" or "FullName" or "Namespace" or "Equals" or "GetHashCode" or "ToString" or "op_Equality" or "op_Inequality")
            return null;
        for (var t = type.BaseType; t is not null; t = t.BaseType) if (t.ToDisplayString() == "System.Attribute") return null;
        return $"{type.Name}.{(member is IMethodSymbol { MethodKind: MethodKind.Constructor } ? "new" : member.Name)}";
    }

    // Follows direct calls from a script's FixedUpdate into the project's other methods.
    private static void CheckInput(OperationBlockAnalysisContext c)
    {
        if (c.OwningSymbol is not IMethodSymbol { Name: "FixedUpdate" } method || !IsGameClass(method.ContainingType, c.Compilation)) return;
        var visited = new HashSet<ISymbol>(SymbolEqualityComparer.Default) { method };
        foreach (var block in c.OperationBlocks)
            foreach (var operation in block.DescendantsAndSelf())
                if (Polls(operation, c.Compilation, visited, c.CancellationToken) is { } device)
                    c.ReportDiagnostic(Diagnostic.Create(Diagnostics.DirectInput, operation.Syntax.GetLocation(), device));
    }
    private static bool IsGameClass(INamedTypeSymbol type, Compilation compilation) =>
        ScriptRules.Find(type, ScriptRules.Script) is not null ||
        compilation.Assembly.GetAttributes().Any(a => a.AttributeClass?.ToDisplayString() == "Sage2.Bindings.Sage2GameAttribute" &&
            a.ConstructorArguments is [{ Value: INamedTypeSymbol game }, ..] && SymbolEqualityComparer.Default.Equals(game, type));

    private static string? Polls(IOperation operation, Compilation compilation, HashSet<ISymbol> visited, CancellationToken cancel)
    {
        ISymbol? target = operation switch
        {
            IInvocationOperation o => o.TargetMethod,
            IPropertyReferenceOperation o => o.Property,
            _ => null
        };
        if (target is null) return null;
        if (target.ContainingType?.ToDisplayString() == "System.Console")
            return target.Name is "Read" or "ReadKey" or "ReadLine" or "KeyAvailable" or "In" ? "Console." + target.Name : null;
        var called = target as IMethodSymbol ?? (target as IPropertySymbol)?.GetMethod;
        if (called is null) return null;
        called = called.OriginalDefinition;
        if (NativeName(called) is { } native) return IsInputName(native) || IsInputName(called.Name) ? called.Name : null;
        if (!SymbolEqualityComparer.Default.Equals(called.ContainingAssembly, compilation.Assembly) || visited.Count > 256 || !visited.Add(called)) return null;
        foreach (var reference in called.DeclaringSyntaxReferences)
        {
            var syntax = reference.GetSyntax(cancel);
#pragma warning disable RS1030 // Only for methods that a FixedUpdate calls, and each of them once.
            var model = compilation.GetSemanticModel(syntax.SyntaxTree);
#pragma warning restore RS1030
            foreach (var body in syntax.ChildNodes().Where(static n => n is BlockSyntax or ArrowExpressionClauseSyntax).DefaultIfEmpty(syntax))
                if (model.GetOperation(body, cancel) is { } root)
                    foreach (var inner in root.DescendantsAndSelf())
                        if (Polls(inner, compilation, visited, cancel) is { } device) return device;
        }
        return null;
    }
    private static string? NativeName(IMethodSymbol method)
    {
        if (method.GetDllImportData() is { } import) return import.EntryPointName ?? method.Name;
        if (ScriptRules.Find(method, "System.Runtime.InteropServices.LibraryImportAttribute") is not { } library) return null;
        foreach (var argument in library.NamedArguments) if (argument is { Key: "EntryPoint", Value.Value: string name }) return name;
        return method.Name;
    }
    private static readonly string[] InputWords = ["key", "mouse", "cursor", "gamepad", "joystick", "joypad", "controller", "touch", "xinput", "input"];
    private static bool IsInputName(string name) => InputWords.Any(w => name.Contains(w, StringComparison.OrdinalIgnoreCase));
}
