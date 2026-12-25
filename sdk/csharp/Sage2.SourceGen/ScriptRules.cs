// SPDX-License-Identifier: Apache-2.0
// What makes a script valid. The analyzer reports what the generator leaves out, so both ask here.
using System.Collections.Immutable;
using Microsoft.CodeAnalysis;
using Microsoft.CodeAnalysis.CSharp;
using Microsoft.CodeAnalysis.CSharp.Syntax;

namespace Sage2.SourceGen;

internal static class ScriptRules
{
    public const string Script = "Sage2.Bindings.Sage2ScriptAttribute", Inspect = "Sage2.Bindings.Sage2InspectAttribute",
        AssetRef = "Sage2.Bindings.Sage2AssetRefAttribute", SceneRef = "Sage2.Bindings.Sage2SceneRefAttribute";

    public static AttributeData? Find(ISymbol symbol, string attribute)
    {
        foreach (var a in symbol.GetAttributes())
            if (a.AttributeClass?.ToDisplayString() == attribute) return a;
        return null;
    }
    public static string? Argument(AttributeData attribute) =>
        attribute.ConstructorArguments is [{ Value: string text }, ..] ? text : null;

    public static bool IsPartial(INamedTypeSymbol type) => type.DeclaringSyntaxReferences.Any(static r =>
        r.GetSyntax() is ClassDeclarationSyntax c && c.Modifiers.Any(static m => m.IsKind(SyntaxKind.PartialKeyword)));
    public static bool ValidClass(INamedTypeSymbol type) =>
        type.DeclaredAccessibility == Accessibility.Public && !type.IsGenericType && IsPartial(type);

    /// <summary>0 float, 1 int, 2 bool; null for anything else.</summary>
    public static uint? InspectKind(ISymbol member) => (member as IFieldSymbol)?.Type.SpecialType switch
    {
        SpecialType.System_Single => 0,
        SpecialType.System_Int32 => 1,
        SpecialType.System_Boolean => 2,
        _ => null
    };
    public static (float Min, float Max, float Step) Range(AttributeData inspect)
    {
        float min = -1000f, max = 1000f, step = 0.1f;
        foreach (var argument in inspect.NamedArguments)
        {
            if (argument.Value.Value is not float value) continue;
            if (argument.Key == "Min") min = value;
            else if (argument.Key == "Max") max = value;
            else if (argument.Key == "Step") step = value;
        }
        return (min, max, step > 0f ? step : 0.1f);
    }

    public static bool ValidReference(ISymbol member, bool asset) =>
        member is IFieldSymbol { IsReadOnly: false, IsConst: false, IsStatic: false } field && Find(field.ContainingType, Script) is not null &&
        field.Type.SpecialType == (asset ? SpecialType.System_UInt64 : SpecialType.System_String);
}
