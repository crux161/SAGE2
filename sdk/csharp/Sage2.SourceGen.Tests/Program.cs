// SPDX-License-Identifier: Apache-2.0
// Usage: Sage2.SourceGen.Tests TEMPLATE_SCRIPTS ROSLYN_FOLDER...
using System.Runtime.CompilerServices;
using System.Runtime.Loader;

if (args.Length < 2) { Console.Error.WriteLine("usage: Sage2.SourceGen.Tests TEMPLATE_SCRIPTS ROSLYN_FOLDER..."); return 2; }
AssemblyLoadContext.Default.Resolving += (context, name) => args[1..].Select(folder => Path.Combine(folder, name.Name + ".dll"))
    .Where(File.Exists).Select(context.LoadFromAssemblyPath).FirstOrDefault();
return Start(args[0]);

// Not inlined: compiling the call to Tests loads Roslyn, and the line above must have run by then.
[MethodImpl(MethodImplOptions.NoInlining)]
static int Start(string template) => Sage2.SourceGen.Tests.Tests.Run(template);
