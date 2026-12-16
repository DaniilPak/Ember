// EmberBuildTool: finds every *.module.json under the engine root, turns the module graph
// into a ninja file and runs it. Plays the role UnrealBuildTool plays for UE.
//
//   ember build [targets...] [-c Debug|Development]
//   ember run <Program> [-c config] [-- program args]
//   ember test [-c config]
//   ember gen            write the ninja file and compile_commands.json only
//   ember clean

using System.Diagnostics;
using System.Text;
using System.Text.Json;

return BuildTool.Run(args);

sealed class Module
{
    public string Name { get; set; } = "";
    public string Type { get; set; } = "Library"; // Library | Program
    public List<string> Dependencies { get; set; } = new();
    public List<string> Frameworks { get; set; } = new();

    public string Directory = "";           // relative to the root
    public List<string> Sources = new();    // relative to the root
    public bool IsProgram => Type.Equals("Program", StringComparison.OrdinalIgnoreCase);
}

static class BuildTool
{
    static readonly string[] SourceRoots = { "Engine/Source", "Programs" };

    public static int Run(string[] args)
    {
        string root = System.IO.Directory.GetCurrentDirectory();
        string config = "Development";
        var positional = new List<string>();
        var passthrough = new List<string>();

        for (int i = 0; i < args.Length; i++)
        {
            string a = args[i];
            if (a == "--") { passthrough.AddRange(args.Skip(i + 1)); break; }
            if (a == "--root" && i + 1 < args.Length) { root = Path.GetFullPath(args[++i]); continue; }
            if ((a == "-c" || a == "--config") && i + 1 < args.Length) { config = args[++i]; continue; }
            positional.Add(a);
        }

        if (config != "Debug" && config != "Development")
            return Fail($"unknown config '{config}' (use Debug or Development)");

        string command = positional.Count > 0 ? positional[0] : "help";
        var rest = positional.Skip(1).ToList();

        try
        {
            switch (command)
            {
                case "gen":
                    Generate(root, config);
                    return 0;
                case "build":
                    return Build(root, config, rest);
                case "run":
                    if (rest.Count == 0) return Fail("run needs a program name");
                    return RunProgram(root, config, rest[0], passthrough);
                case "test":
                    return RunProgram(root, config, "Tests", passthrough);
                case "clean":
                    string buildDir = Path.Combine(root, "Build");
                    if (System.IO.Directory.Exists(buildDir)) System.IO.Directory.Delete(buildDir, true);
                    return 0;
                default:
                    Console.WriteLine("usage: ember <build|run|test|gen|clean> [targets] [-c Debug|Development] [-- args]");
                    return command == "help" ? 0 : 1;
            }
        }
        catch (BuildException e)
        {
            return Fail(e.Message);
        }
    }

    sealed class BuildException : Exception
    {
        public BuildException(string message) : base(message) { }
    }

    static int Fail(string message)
    {
        Console.Error.WriteLine($"ember: {message}");
        return 1;
    }

    // ---- module discovery ---------------------------------------------------------------

    static List<Module> LoadModules(string root)
    {
        var modules = new List<Module>();
        var options = new JsonSerializerOptions
        {
            PropertyNameCaseInsensitive = true,
            ReadCommentHandling = JsonCommentHandling.Skip,
            AllowTrailingCommas = true,
        };

        foreach (string sourceRoot in SourceRoots)
        {
            string dir = Path.Combine(root, sourceRoot);
            if (!System.IO.Directory.Exists(dir)) continue;

            foreach (string file in System.IO.Directory.EnumerateFiles(dir, "*.module.json", SearchOption.AllDirectories).OrderBy(f => f, StringComparer.Ordinal))
            {
                Module module = JsonSerializer.Deserialize<Module>(File.ReadAllText(file), options)
                    ?? throw new BuildException($"cannot parse {file}");
                if (module.Name.Length == 0) throw new BuildException($"{file}: module has no Name");

                string moduleDir = Path.GetDirectoryName(file)!;
                module.Directory = Rel(root, moduleDir);
                module.Sources = System.IO.Directory.EnumerateFiles(moduleDir, "*", SearchOption.AllDirectories)
                    .Where(f => f.EndsWith(".cpp") || f.EndsWith(".mm"))
                    .Select(f => Rel(root, f))
                    .OrderBy(f => f, StringComparer.Ordinal)
                    .ToList();
                modules.Add(module);
            }
        }

        var byName = new Dictionary<string, Module>();
        foreach (Module m in modules)
        {
            if (!byName.TryAdd(m.Name, m)) throw new BuildException($"module '{m.Name}' is defined twice");
        }
        foreach (Module m in modules)
        {
            foreach (string dep in m.Dependencies)
            {
                if (!byName.TryGetValue(dep, out Module? target)) throw new BuildException($"{m.Name} depends on unknown module '{dep}'");
                if (target.IsProgram) throw new BuildException($"{m.Name} depends on program '{dep}'");
            }
        }
        return modules;
    }

    // Dependencies of a module, dependents before the modules they depend on (link order).
    static List<Module> LinkOrder(Module start, Dictionary<string, Module> byName)
    {
        var order = new List<Module>();
        var state = new Dictionary<string, int>(); // 1 = visiting, 2 = done

        void Visit(Module m)
        {
            if (state.TryGetValue(m.Name, out int s))
            {
                if (s == 1) throw new BuildException($"dependency cycle through module '{m.Name}'");
                return;
            }
            state[m.Name] = 1;
            foreach (string dep in m.Dependencies) Visit(byName[dep]);
            state[m.Name] = 2;
            order.Add(m);
        }

        foreach (string dep in start.Dependencies) Visit(byName[dep]);
        order.Reverse();
        return order;
    }

    // ---- ninja generation ---------------------------------------------------------------

    static string Rel(string root, string path) => Path.GetRelativePath(root, path).Replace('\\', '/');

    static string NinjaEscape(string path) => path.Replace("$", "$$").Replace(" ", "$ ").Replace(":", "$:");

    static string NinjaPath(string root, string config) => Path.Combine(root, "Build", config, "build.ninja");

    static List<Module> Generate(string root, string config)
    {
        List<Module> modules = LoadModules(root);
        var byName = modules.ToDictionary(m => m.Name);
        string buildDir = $"Build/{config}";

        string optimization = config == "Debug" ? "-O0 -DEMBER_DEBUG=1" : "-O2 -DEMBER_DEBUG=0";
        string rootDefine = "-DEMBER_ROOT_DIR='\"" + root.Replace('\\', '/') + "\"'";

        var sb = new StringBuilder();
        sb.AppendLine("# Generated by EmberBuildTool. Do not edit.");
        sb.AppendLine("ninja_required_version = 1.10");
        sb.AppendLine($"builddir = {buildDir}");
        sb.AppendLine("cxx = clang++");
        sb.AppendLine($"cflags = -std=c++20 -g {optimization} -Wall -Wextra -Wno-unused-parameter -fno-exceptions -fno-rtti -IEngine/Source {rootDefine}");
        sb.AppendLine();
        sb.AppendLine("rule cxx");
        sb.AppendLine("  command = $cxx -MD -MF $out.d $cflags -c $in -o $out");
        sb.AppendLine("  depfile = $out.d");
        sb.AppendLine("  deps = gcc");
        sb.AppendLine("  description = Compile $in");
        sb.AppendLine();
        sb.AppendLine("rule objcxx");
        sb.AppendLine("  command = $cxx -MD -MF $out.d $cflags -fobjc-arc -c $in -o $out");
        sb.AppendLine("  depfile = $out.d");
        sb.AppendLine("  deps = gcc");
        sb.AppendLine("  description = Compile $in");
        sb.AppendLine();
        sb.AppendLine("rule lib");
        sb.AppendLine("  command = rm -f $out && ar rcs $out $in");
        sb.AppendLine("  description = Archive $out");
        sb.AppendLine();
        sb.AppendLine("rule link");
        sb.AppendLine("  command = $cxx $in $libs $frameworks -o $out");
        sb.AppendLine("  description = Link $out");
        sb.AppendLine();

        var objects = new Dictionary<string, List<string>>();
        foreach (Module m in modules)
        {
            var list = new List<string>();
            foreach (string src in m.Sources)
            {
                string inside = src.Substring(m.Directory.Length).TrimStart('/');
                string obj = $"{buildDir}/obj/{m.Name}/{inside}.o";
                string rule = src.EndsWith(".mm") ? "objcxx" : "cxx";
                sb.AppendLine($"build {NinjaEscape(obj)}: {rule} {NinjaEscape(src)}");
                list.Add(obj);
            }
            objects[m.Name] = list;
        }
        sb.AppendLine();

        string LibPath(Module m) => $"{buildDir}/lib/lib{m.Name}.a";

        foreach (Module m in modules.Where(m => !m.IsProgram))
        {
            if (objects[m.Name].Count == 0) continue;
            sb.AppendLine($"build {NinjaEscape(LibPath(m))}: lib {string.Join(' ', objects[m.Name].Select(NinjaEscape))}");
            sb.AppendLine($"build {m.Name}: phony {NinjaEscape(LibPath(m))}");
        }
        sb.AppendLine();

        var programs = new List<string>();
        foreach (Module m in modules.Where(m => m.IsProgram))
        {
            List<Module> deps = LinkOrder(m, byName);
            var libs = deps.Where(d => objects[d.Name].Count > 0).Select(LibPath).ToList();
            var frameworks = deps.Append(m).SelectMany(d => d.Frameworks).Distinct().OrderBy(f => f, StringComparer.Ordinal);
            string exe = $"{buildDir}/bin/{m.Name}";

            sb.AppendLine($"build {NinjaEscape(exe)}: link {string.Join(' ', objects[m.Name].Select(NinjaEscape))} | {string.Join(' ', libs.Select(NinjaEscape))}");
            sb.AppendLine($"  libs = {string.Join(' ', libs)}");
            sb.AppendLine($"  frameworks = {string.Join(' ', frameworks.Select(f => "-framework " + f))}");
            sb.AppendLine($"build {m.Name}: phony {NinjaEscape(exe)}");
            programs.Add(m.Name);
        }
        sb.AppendLine();
        sb.AppendLine($"default {string.Join(' ', programs)}");

        string ninjaFile = NinjaPath(root, config);
        System.IO.Directory.CreateDirectory(Path.GetDirectoryName(ninjaFile)!);
        string text = sb.ToString();
        if (!File.Exists(ninjaFile) || File.ReadAllText(ninjaFile) != text) File.WriteAllText(ninjaFile, text);

        // compile_commands.json for editors.
        var (code, output) = Capture("ninja", new[] { "-C", root, "-f", $"{buildDir}/build.ninja", "-t", "compdb", "cxx", "objcxx" });
        if (code == 0) File.WriteAllText(Path.Combine(root, "compile_commands.json"), output);

        return modules;
    }

    // ---- commands -------------------------------------------------------------------------

    static int Build(string root, string config, List<string> targets)
    {
        List<Module> modules = Generate(root, config);
        foreach (string t in targets)
        {
            if (!modules.Any(m => m.Name == t)) throw new BuildException($"unknown target '{t}'");
        }
        var ninjaArgs = new List<string> { "-C", root, "-f", $"Build/{config}/build.ninja" };
        ninjaArgs.AddRange(targets);
        return Exec("ninja", ninjaArgs, root);
    }

    static int RunProgram(string root, string config, string program, List<string> programArgs)
    {
        int code = Build(root, config, new List<string> { program });
        if (code != 0) return code;
        string exe = Path.Combine(root, "Build", config, "bin", program);
        return Exec(exe, programArgs, root);
    }

    static int Exec(string file, IEnumerable<string> args, string workingDir)
    {
        var psi = new ProcessStartInfo(file) { WorkingDirectory = workingDir, UseShellExecute = false };
        foreach (string a in args) psi.ArgumentList.Add(a);
        using Process process = Process.Start(psi) ?? throw new BuildException($"cannot start {file}");
        process.WaitForExit();
        return process.ExitCode;
    }

    static (int, string) Capture(string file, IEnumerable<string> args)
    {
        var psi = new ProcessStartInfo(file) { UseShellExecute = false, RedirectStandardOutput = true };
        foreach (string a in args) psi.ArgumentList.Add(a);
        using Process process = Process.Start(psi) ?? throw new BuildException($"cannot start {file}");
        string output = process.StandardOutput.ReadToEnd();
        process.WaitForExit();
        return (process.ExitCode, output);
    }
}
