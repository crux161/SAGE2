// SPDX-License-Identifier: Apache-2.0
using Microsoft.CodeAnalysis;

namespace Sage2.SourceGen;

/// <summary>Everything SAGE2 reports while scripts compile. docs/PROJECTS.md explains each number.</summary>
internal static class Diagnostics
{
    /// <summary>Property of a diagnostic: names to offer instead, one per line.</summary>
    public const string Suggestions = "Suggestions";

    private static DiagnosticDescriptor Rule(string id, string title, string message, DiagnosticSeverity severity = DiagnosticSeverity.Error) =>
        new(id, title, message, "SAGE2", severity, isEnabledByDefault: true);

    public static readonly DiagnosticDescriptor BadScriptClass = Rule("SAGE2001", "Invalid [Sage2Script] declaration",
        "Type '{0}' marked with [Sage2Script] must be public, partial, and non-generic");
    public static readonly DiagnosticDescriptor BadInspectType = Rule("SAGE2002", "Unsupported script member",
        "Member '{0}' of type '{1}' is not supported by [Sage2Inspect]; use a float, int, or bool field");
    public static readonly DiagnosticDescriptor BadReferenceType = Rule("SAGE2002", "Unsupported script member",
        "Member '{0}' cannot carry [{1}]; it must be a writable {2} field of a [Sage2Script] class");
    public static readonly DiagnosticDescriptor BadInspectRange = Rule("SAGE2003", "Invalid [Sage2Inspect] range",
        "Member '{0}' has [Sage2Inspect] Min ({1}) greater than Max ({2})");
    public static readonly DiagnosticDescriptor UnknownReference = Rule("SAGE2004", "Unknown asset or scene",
        "This project has no {0} '{1}'{2}");
    public static readonly DiagnosticDescriptor BadMetadata = Rule("SAGE2004", "Unknown asset or scene",
        "The list of assets and scenes cannot be read: {0}. Open the project in SAGE·Lab or run 'sage2_cli meta'");
    // Warnings, so that a deliberate exception can be marked in the code. Projects treat warnings as errors.
    public static readonly DiagnosticDescriptor Reflection = Rule("SAGE2005", "Reflection in a script",
        "'{0}' looks up code at run time, which Native AOT cannot keep working; name the type or method directly", DiagnosticSeverity.Warning);
    public static readonly DiagnosticDescriptor DirectInput = Rule("SAGE2006", "Direct input in FixedUpdate",
        "FixedUpdate reads the input device through '{0}'; a tick must take its input from input_get, or it cannot be repeated", DiagnosticSeverity.Warning);
}
