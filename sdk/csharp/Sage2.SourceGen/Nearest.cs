// SPDX-License-Identifier: Apache-2.0
// Also compiled into Sage2.CodeFixes, so the two assemblies need not reference each other.
namespace Sage2.SourceGen;

internal static class Nearest
{
    /// <summary>Up to three candidates that look like the text, best first. Ties are in alphabetical order.</summary>
    public static string[] Find(string text, IEnumerable<string> candidates) =>
        [.. candidates.Select(c => (Name: c, Distance: Distance(text, c)))
            .Where(c => c.Distance <= Math.Max(3, text.Length / 2))
            .OrderBy(static c => c.Distance).ThenBy(static c => c.Name, StringComparer.Ordinal)
            .Take(3).Select(static c => c.Name)];

    // Edits needed to turn one into the other, without regard to case.
    private static int Distance(string a, string b)
    {
        var row = new int[b.Length + 1];
        for (int j = 0; j <= b.Length; ++j) row[j] = j;
        for (int i = 1; i <= a.Length; ++i)
        {
            int diagonal = row[0];
            row[0] = i;
            for (int j = 1; j <= b.Length; ++j)
            {
                int cost = char.ToLowerInvariant(a[i - 1]) == char.ToLowerInvariant(b[j - 1]) ? 0 : 1;
                int next = Math.Min(Math.Min(row[j], row[j - 1]) + 1, diagonal + cost);
                diagonal = row[j];
                row[j] = next;
            }
        }
        return row[b.Length];
    }
}
