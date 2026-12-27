// SPDX-License-Identifier: Apache-2.0
using System.Collections.Immutable;
using Microsoft.CodeAnalysis;
using Microsoft.CodeAnalysis.CodeActions;
using Microsoft.CodeAnalysis.CodeFixes;
using Microsoft.CodeAnalysis.CSharp;
using Microsoft.CodeAnalysis.CSharp.Syntax;
using Sage2.SourceGen;

namespace Sage2.CodeFixes;

// Without the usual [Shared]: it would tie this file to the SDK's own version of System.Composition, and an
// editor with an older one then drops every fix without a word. Roslyn creates fixes from packages itself.
[ExportCodeFixProvider(LanguageNames.CSharp, Name = nameof(ScriptCodeFixes))]
public sealed class ScriptCodeFixes : CodeFixProvider
{
    // CS0117: a type has no such member. That is what a renamed asset looks like: Sage2Assets.OldName.
    public override ImmutableArray<string> FixableDiagnosticIds { get; } = ["SAGE2001", "SAGE2003", "SAGE2004", "CS0117"];
    public override FixAllProvider GetFixAllProvider() => WellKnownFixAllProviders.BatchFixer;

    public override async Task RegisterCodeFixesAsync(CodeFixContext context)
    {
        if (await context.Document.GetSyntaxRootAsync(context.CancellationToken).ConfigureAwait(false) is not { } root) return;
        foreach (var diagnostic in context.Diagnostics)
        {
            var node = root.FindNode(diagnostic.Location.SourceSpan, getInnermostNodeForTie: true);
            void offer(string title, SyntaxNode old, SyntaxNode replacement) => context.RegisterCodeFix(
                CodeAction.Create(title, _ => Task.FromResult(context.Document.WithSyntaxRoot(root.ReplaceNode(old, replacement))), title), diagnostic);

            switch (diagnostic.Id)
            {
                // A generic class needs a decision that only its author can make.
                case "SAGE2001" when node.FirstAncestorOrSelf<ClassDeclarationSyntax>() is { TypeParameterList: null, Parent: not TypeDeclarationSyntax } type:
                    offer("Make the class public and partial", type, PublicPartial(type));
                    break;
                case "SAGE2003" when node.FirstAncestorOrSelf<FieldDeclarationSyntax>() is { } field && Range(field) is ({ } min, { } max):
                    offer("Swap Min and Max", field, field.ReplaceNodes([min, max],
                        (old, _) => (old == min ? max : min).WithTriviaFrom(old)));
                    break;
                case "SAGE2004" when (node.FirstAncestorOrSelf<LiteralExpressionSyntax>() ?? node.DescendantNodes().OfType<LiteralExpressionSyntax>().FirstOrDefault()) is { } text:
                    if (!diagnostic.Properties.TryGetValue("Suggestions", out string? names) || string.IsNullOrEmpty(names)) break;
                    foreach (string name in names.Split('\n'))
                        offer($"Change to '{name}'", text, SyntaxFactory.LiteralExpression(SyntaxKind.StringLiteralExpression, SyntaxFactory.Literal(name)).WithTriviaFrom(text));
                    break;
                case "CS0117" when node.FirstAncestorOrSelf<MemberAccessExpressionSyntax>() is { Name: IdentifierNameSyntax wrong } access:
                    var model = await context.Document.GetSemanticModelAsync(context.CancellationToken).ConfigureAwait(false);
                    if (model?.GetSymbolInfo(access.Expression, context.CancellationToken).Symbol is not INamedTypeSymbol
                        { Name: "Sage2Assets" or "Sage2Scenes" or "Sage2Inputs" or "Sage2Biomes", ContainingNamespace.IsGlobalNamespace: true } list) break;
                    foreach (string name in Nearest.Find(wrong.Identifier.ValueText, list.GetMembers().OfType<IFieldSymbol>().Select(static f => f.Name)))
                    {
                        string written = SyntaxFacts.GetKeywordKind(name) == SyntaxKind.None ? name : "@" + name;
                        offer($"Change to '{name}'", wrong, SyntaxFactory.IdentifierName(SyntaxFactory.ParseToken(written)).WithTriviaFrom(wrong));
                    }
                    break;
            }
        }
    }

    private static ClassDeclarationSyntax PublicPartial(ClassDeclarationSyntax type)
    {
        var trivia = type.GetLeadingTrivia();
        // 'partial' must come last; 'file' and the other access levels go.
        var kept = type.Modifiers.Where(static m => !m.IsKind(SyntaxKind.PublicKeyword) && !m.IsKind(SyntaxKind.InternalKeyword) && !m.IsKind(SyntaxKind.PrivateKeyword) &&
            !m.IsKind(SyntaxKind.ProtectedKeyword) && !m.IsKind(SyntaxKind.FileKeyword) && !m.IsKind(SyntaxKind.PartialKeyword));
        static SyntaxToken word(SyntaxKind kind) => SyntaxFactory.Token(kind).WithTrailingTrivia(SyntaxFactory.Space);
        // Comments between the attributes and the class stay in front of it.
        var before = type.AttributeLists.Count > 0 ? (type.Modifiers.Count > 0 ? type.Modifiers[0] : type.Keyword).LeadingTrivia : default;
        var modifiers = new List<SyntaxToken> { word(SyntaxKind.PublicKeyword).WithLeadingTrivia(before) };
        modifiers.AddRange(kept.Select(static m => m.WithLeadingTrivia().WithTrailingTrivia(SyntaxFactory.Space)));
        modifiers.Add(word(SyntaxKind.PartialKeyword));
        return type.WithKeyword(type.Keyword.WithLeadingTrivia()).WithModifiers(SyntaxFactory.TokenList(modifiers)).WithLeadingTrivia(trivia);
    }

    private static (ExpressionSyntax? Min, ExpressionSyntax? Max) Range(FieldDeclarationSyntax field)
    {
        var arguments = field.AttributeLists.SelectMany(static l => l.Attributes).Where(static a => a.Name.ToString().Contains("Sage2Inspect", StringComparison.Ordinal))
            .SelectMany(static a => a.ArgumentList?.Arguments ?? default).ToList();
        ExpressionSyntax? named(string name) => arguments.FirstOrDefault(a => a.NameEquals?.Name.Identifier.ValueText == name)?.Expression;
        return (named("Min"), named("Max"));
    }
}
