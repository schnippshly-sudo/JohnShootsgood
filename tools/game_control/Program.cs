using System.ComponentModel;
using System.Collections.Concurrent;
using System.Diagnostics;
using System.IO.Pipes;
using System.Text.Json;
using System.Security.Cryptography;
using System.Text;
using System.IO.Compression;
using System.Runtime.InteropServices;
using ModelContextProtocol.Protocol;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;
using Microsoft.Extensions.Logging;
using ModelContextProtocol.Server;

if (args.Length > 0 && string.Equals(args[0], "--cli", StringComparison.OrdinalIgnoreCase))
{
    Environment.ExitCode = await GameControlCli.RunAsync(args.Skip(1).ToArray());
    return;
}

var builder = Host.CreateApplicationBuilder(args);
builder.Logging.AddConsole(options => options.LogToStandardErrorThreshold = LogLevel.Trace);
builder.Services.AddMcpServer()
    .WithStdioServerTransport()
    .WithToolsFromAssembly();
await builder.Build().RunAsync();

[McpServerToolType]
public static class GameControlTools
{
[McpServerTool(Name = "game_launch_campaign", ReadOnly = false, Destructive = false), Description("Configure and launch one supported CoD4 campaign map with a validated four-slot human/companion roster, exclusive physical XInput ownership, viewport selection, display settings, and an optional persistent JSG home. The response includes observed process, map and foreground state.")]
    public static async Task<string> GameLaunchCampaign(
        [Description("Absolute path to a development KisakCOD-Unified.exe under Build\\JohnShootsgood.")] string executable_path,
        [Description("Supported CoD4 campaign map name.")] string map,
        [Description("Exactly four slot types in order: human, companion, or empty.")] string[] participant_types,
        [Description("Exactly four input owners: keyboard_mouse for P1, xinput0-xinput3 for humans, none for companions.")] string[] input_devices,
        [Description("Enabled viewport slot numbers from 0 through 3. Supported layouts have 1, 2, or 4 views.")] int[] enabled_viewports,
        [Description("Requested render resolution WIDTHxHEIGHT.")] string resolution,
        [Description("FPS cap from 30 through 360.")] int fps_cap,
        [Description("windowed or fullscreen.")] string window_mode,
        [Description("Absolute CoD4 retail content root.")] string cod4_root,
        [Description("Absolute WaW retail content root required by unified runtime startup.")] string waw_root,
        [Description("True launches an interactive foreground game; false opts into non-activating background automation.")] bool foreground = true,
        [Description("Optional current or legacy persistent JSG home path. Use this when a staged campaign fastfile must be loaded by the launch.")] string? home_path = null)
    {
        if (!System.Text.RegularExpressions.Regex.IsMatch(map ?? "", "^[a-z0-9_]{1,63}$", System.Text.RegularExpressions.RegexOptions.IgnoreCase)
            || participant_types is null || participant_types.Length != 4 || input_devices is null || input_devices.Length != 4
            || enabled_viewports is null || enabled_viewports.Distinct().Count() != enabled_viewports.Length
            || enabled_viewports.Any(view => view is < 0 or > 3) || !enabled_viewports.Contains(0)
            || enabled_viewports.Length is not (1 or 2 or 4) || fps_cap is < 30 or > 360
            || !System.Text.RegularExpressions.Regex.IsMatch(resolution ?? "", "^[0-9]{3,4}x[0-9]{3,4}$")
            || window_mode is not ("windowed" or "fullscreen"))
            return "{\"launched\":false,\"error\":\"Invalid campaign configuration; check map, four participant slots, unique viewports, display mode, resolution and FPS cap.\"}";

        var assignments = new string[4];
        var usedPads = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        for (var i = 0; i < 4; i++)
        {
            var type = participant_types[i]?.ToLowerInvariant();
            var device = input_devices[i]?.ToLowerInvariant();
            if (type == "companion" && device == "none") assignments[i] = "ai";
            else if (type == "empty" && i > 0 && device == "none") assignments[i] = "empty";
            else if (type == "human" && i == 0 && device == "keyboard_mouse") assignments[i] = "human:km";
            else if (type == "human" && i > 0 && System.Text.RegularExpressions.Regex.IsMatch(device ?? "", "^xinput[0-3]$"))
            {
                if (!usedPads.Add(device!)) return "{\"launched\":false,\"error\":\"A physical controller cannot be assigned to multiple participants.\"}";
                assignments[i] = "human:x" + device![6];
            }
            else return "{\"launched\":false,\"error\":\"P1 must be human with keyboard_mouse; humans in other slots require unique xinput0-xinput3; companions require none.\"}";
        }
        var viewMask = string.Concat(Enumerable.Range(0, 4).Select(slot => enabled_viewports.Contains(slot) ? '1' : '0'));
        var companionViewStates = Enumerable.Range(0, 4).Where(i => participant_types[i].Equals("companion", StringComparison.OrdinalIgnoreCase))
            .Select(i => enabled_viewports.Contains(i)).Distinct().Count();
        if (companionViewStates > 1)
            return "{\"launched\":false,\"error\":\"This renderer enables companion viewports as a group; select all or none of the companion slots.\"}";

        // The engine currently requires an initialized MP runtime before it can reserve lobby participants.
        // mp_crash is only the setup host; the validated native lobby command switches directly to map.
        var command = $"jsg_campaign_configure {map} {fps_cap} {resolution} {window_mode} {viewMask} {string.Join(' ', assignments)}";
        var startText = await GameProcessManager.LaunchAsync(executable_path, map!, cod4_root, waw_root,
            "KisakCOD-MpRuntime.dll", resolution, !foreground, home_path, command);
        using var startDoc = JsonDocument.Parse(startText);
        var startRoot = startDoc.RootElement;
        if (!startRoot.TryGetProperty("launched", out var launched) || !launched.GetBoolean()
            || !startRoot.TryGetProperty("processId", out var pidElement))
        {
            var crash = startRoot.TryGetProperty("sessionId", out var failedSession)
                ? await GameCrashReport(failedSession.GetString() ?? "") : "{}";
            return JsonSerializer.Serialize(new { launch = startRoot.Clone(), exitReport = JsonDocument.Parse(crash).RootElement.Clone() });
        }
        var pid = pidElement.GetInt32();
        var activeText = await GameWaitFor("client_active", "true", null, 60000, pid);
        using var activeDoc = JsonDocument.Parse(activeText);
        if (!activeDoc.RootElement.TryGetProperty("reached", out var activeReached) || !activeReached.GetBoolean())
        {
            var activeSessionId = startRoot.TryGetProperty("sessionId", out var activeSession) ? activeSession.GetString() : null;
            var crash = activeSessionId is null ? "{}" : await GameCrashReport(activeSessionId);
            var diagnostics = await GameDiagnostics(pid);
            return JsonSerializer.Serialize(new { launched = false, launch = startRoot.Clone(), activeWait = activeDoc.RootElement.Clone(), diagnostics = JsonDocument.Parse(diagnostics).RootElement.Clone(), exitReport = JsonDocument.Parse(crash).RootElement.Clone() });
        }
        var serverText = await GameWaitFor("server_running", "true", null, 120000, pid);
        using var serverDoc = JsonDocument.Parse(serverText);
        var clientText = await GameWaitFor("client_active", "true", null, 120000, pid);
        using var clientDoc = JsonDocument.Parse(clientText);
        var mapText = await GameWaitFor("map_name", map, null, 120000, pid);
        var statusText = await GameStatus(pid);
        var desktopText = GameDesktopStatus(pid);
        var diagnosticsText = await GameDiagnostics(pid);
        using var diagnosticsDoc = JsonDocument.Parse(diagnosticsText);
        var serverReady = serverDoc.RootElement.TryGetProperty("reached", out var serverReached) && serverReached.GetBoolean();
        var clientReady = clientDoc.RootElement.TryGetProperty("reached", out var clientReached) && clientReached.GetBoolean();
        var mapReady = JsonDocument.Parse(mapText).RootElement.TryGetProperty("reached", out var mapReached) && mapReached.GetBoolean();
        var hasFatalEngineError = diagnosticsDoc.RootElement.TryGetProperty("recentEngineErrors", out var recentEngineErrors)
            && recentEngineErrors.ValueKind == JsonValueKind.Array && recentEngineErrors.GetArrayLength() > 0;
        var homePath = startRoot.TryGetProperty("homePath", out var homeElement) ? homeElement.GetString() : null;
        var authoredMainMarker = $"CoD4 campaign co-op startup: retail {map} main reached its first yield or return.";
        var authoredMissionScriptStarted = false;
        if (!string.IsNullOrWhiteSpace(homePath))
        {
            var modsPath = Path.Combine(homePath, "mp", "mods");
            if (Directory.Exists(modsPath))
                authoredMissionScriptStarted = Directory.EnumerateFiles(modsPath, "console_mp.log", SearchOption.AllDirectories)
                    .Any(path => File.ReadAllText(path).Contains(authoredMainMarker, StringComparison.OrdinalIgnoreCase));
        }
        return JsonSerializer.Serialize(new
        {
            launched = serverReady && clientReady && mapReady && !hasFatalEngineError && authoredMissionScriptStarted
                && statusText.Contains("\"online\":true", StringComparison.Ordinal) && statusText.Contains("\"mapName\":\"" + map + "\"", StringComparison.OrdinalIgnoreCase),
            requested = new { map, participant_types, input_devices, enabled_viewports, resolution, fps_cap, window_mode, foreground },
            startupCampaignCommand = command,
            serverWait = serverDoc.RootElement.Clone(),
            clientWait = clientDoc.RootElement.Clone(),
            mapWait = JsonDocument.Parse(mapText).RootElement.Clone(),
            diagnostics = diagnosticsDoc.RootElement.Clone(),
            authoredMissionScriptStarted,
            status = JsonDocument.Parse(statusText).RootElement.Clone(),
            desktop = JsonDocument.Parse(desktopText).RootElement.Clone(),
            sessionId = startRoot.TryGetProperty("sessionId", out var sid) ? sid.GetString() : null,
            processId = pid
        });
    }

    [McpServerTool(Name = "game_launch", ReadOnly = false, Destructive = false), Description("Launch one MCP-owned development game instance in a visible, interactive foreground window by default. Set background_automation=true only for automated testing that must not take focus. Uses an isolated home folder; never attaches ownership to a manually started game.")]
    public static Task<string> GameLaunch(
        [Description("Absolute path to the development KisakCOD-Unified.exe under Build\\JohnShootsgood; actor-release is rejected.")] string executable_path,
        [Description("Initial engine map, such as blackout, nazi_zombie_prototype, or mp_crash.")] string map,
        [Description("Absolute CoD4 retail content root.")] string cod4_root,
        [Description("Absolute World at War retail content root.")] string waw_root,
        [Description("Expected active gameplay runtime DLL name. Unified builds use KisakCOD-MpRuntime.dll only.")] string expected_runtime_dll = "KisakCOD-MpRuntime.dll",
        [Description("Windowed render mode such as 1280x720; when omitted, the persisted JSG r_mode is used (1280x720 by default). It must exist on the active display adapter.")] string? resolution = null,
        [Description("Opt in to visible but unfocused, non-interactive background automation. False by default so the game opens ready to play.")] bool background_automation = false,
        [Description("Optional existing persistent JSG home path. The isolated MCP session receives the persisted shared settings from C:\\CODmashup\\Runtime\\JohnShootsgood\\home before launch.")] string? home_path = null)
        => GameProcessManager.LaunchAsync(executable_path, map, cod4_root, waw_root, expected_runtime_dll, resolution, background_automation, home_path);

    [McpServerTool(Name = "game_shutdown", ReadOnly = false, Destructive = true), Description("Gracefully stop only an MCP-owned background game session identified by its unguessable session ID. If it does not exit, terminate only that verified owned process after a bounded wait.")]
    public static Task<string> GameShutdown([Description("Session ID returned by game_launch.")] string session_id)
        => GameProcessManager.ShutdownAsync(session_id);

    [McpServerTool(Name = "game_crash_report", ReadOnly = true), Description("Inspect exit state, persistent native exception reports, minidumps, symbolized stacks, and crash-session logs for an MCP-owned test session.")]
    public static Task<string> GameCrashReport([Description("Session ID returned by game_launch.")] string session_id)
        => GameProcessManager.CrashReportAsync(session_id);

    [McpServerTool(Name = "game_desktop_status", ReadOnly = true), Description("Observe the game's window activation, visibility, virtual-screen cursor, and clip state without changing desktop input or focus.")]
    public static string GameDesktopStatus([Description("Optional game process ID.")] int? process_id = null)
        => DesktopIsolation.ReadStatus(process_id);

    [McpServerTool(Name = "game_gpu_status", ReadOnly = true), Description("Report the active D3D9 device state; GPU timing is explicitly unavailable unless the renderer provides a validated timer.")]
    public static Task<string> GameGpuStatus([Description("Optional game process ID.")] int? process_id = null)
        => GameRuntimeDiagnostics.GpuStatusAsync(process_id);

    [McpServerTool(Name = "game_diagnostics", ReadOnly = true), Description("Return the current game state, recent engine errors and script errors, and an explicit list of metrics this build does not expose.")]
    public static Task<string> GameDiagnostics([Description("Optional game process ID.")] int? process_id = null)
        => GameRuntimeDiagnostics.DiagnosticsAsync(process_id);

    [McpServerTool(Name = "game_performance", ReadOnly = true), Description("Collect a bounded 1 to 30 second sample of observed frame intervals, process CPU time, and memory. GPU time and server tick time are reported unavailable when not instrumented.")]
    public static Task<string> GamePerformance([Description("Sample window in seconds, from 1 through 30.")] int sample_seconds = 5,
        [Description("Optional game process ID.")] int? process_id = null)
        => GameRuntimeDiagnostics.PerformanceAsync(sample_seconds, process_id);

    [McpServerTool(Name = "game_status", ReadOnly = true), Description("Find the currently running unified game process and report its active runtime, map, frame counter, server state, and last completed remote command. This never starts a game." )]
    public static Task<string> GameStatus([Description("Optional PID when more than one game process is running.")] int? process_id = null)
        => GameBridge.StatusAsync(process_id);

    [McpServerTool(Name = "game_info", ReadOnly = true), Description("Return the running unified game's PID, executable and isolated home paths, active runtime, and local pipe identity. This never starts a game.")]
    public static Task<string> GameInfo([Description("Optional PID when more than one game process is running.")] int? process_id = null)
        => GameBridge.RequestAsync("info", process_id);

    [McpServerTool(Name = "game_command", ReadOnly = false, Destructive = false), Description("Queue one safe, single-line engine console command for execution through the game's normal main-frame command buffer. Returns a command ID; use game_wait_for with condition command_executed to confirm execution. Shell commands and command chaining are not supported.")]
    public static Task<string> GameCommand([Description("One engine console command, up to 1024 printable characters. Do not include newlines, semicolons, or quotes.")] string command,
        [Description("Optional PID when more than one game process is running.")] int? process_id = null)
    {
        if (string.IsNullOrWhiteSpace(command) || command.Length > 1024 || command.Any(c => c < 32 || c > 126 || c is ';' or '"' or '\'' or '\t'))
            return Task.FromResult("{\"accepted\":false,\"error\":\"Use one printable engine command without quotes, tabs, semicolons, or line breaks.\"}");
        return GameBridge.RequestAsync("command\t" + command, process_id);
    }

    [McpServerTool(Name = "game_logs", ReadOnly = true), Description("Read a page from the persistent session console log when available; continue with the returned byte cursor until truncated is false. Falls back to the live in-memory log ring for non-owned processes.")]
    public static Task<string> GameLogs([Description("Byte cursor from a previous result; use 0 to read from the beginning of the persisted session log.")] long cursor = 0,
        [Description("Maximum number of lines, from 1 to 200.")] int line_limit = 100,
        [Description("Optional PID when more than one game process is running.")] int? process_id = null)
    {
        if (cursor < 0 || line_limit is < 1 or > 200)
            return Task.FromResult("{\"error\":\"cursor must be nonnegative and line_limit must be between 1 and 200\"}");
        return GameProcessManager.ReadLogsAsync(cursor, line_limit, process_id);
    }

    [McpServerTool(Name = "game_capture", ReadOnly = true), Description("Capture the current fully composed game backbuffer on the D3D9 render thread and return the current pixels as an inspectable PNG image. Requires an MCP-owned background session.")]
    public static Task<CallToolResult> GameCapture([Description("Optional PID when more than one game process is running.")] int? process_id = null)
        => GameBridge.CaptureAsync(process_id);

    [McpServerTool(Name = "game_capture_target", ReadOnly = true), Description("Capture the final composed D3D9 backbuffer, optionally cropped. Other named targets are reported unavailable unless the renderer registers them.")]
    public static Task<CallToolResult> GameCaptureTarget(
        [Description("Currently available target: final_composed_color.")] string target_name = "final_composed_color",
        [Description("Optional crop X coordinate in source pixels.")] int? x = null,
        [Description("Optional crop Y coordinate in source pixels.")] int? y = null,
        [Description("Optional crop width in source pixels.")] int? width = null,
        [Description("Optional crop height in source pixels.")] int? height = null,
        [Description("Optional game process ID.")] int? process_id = null)
        => GameBridge.CaptureAsync(process_id, target_name, x, y, width, height);

    [McpServerTool(Name = "game_compare_images", ReadOnly = true), Description("Compare two prior game_capture images, returning side-by-side, absolute-difference, and amplified-difference images with pixel statistics.")]
    public static CallToolResult GameCompareImages(
        [Description("Image ID returned by game_capture.")] long before_image_id,
        [Description("Image ID returned by game_capture.")] long after_image_id,
        [Description("Optional shared crop X coordinate.")] int? x = null,
        [Description("Optional shared crop Y coordinate.")] int? y = null,
        [Description("Optional shared crop width.")] int? width = null,
        [Description("Optional shared crop height.")] int? height = null,
        [Description("Difference amplification from 1 to 16.")] int amplification = 4)
        => GameImageAnalysis.Compare(before_image_id, after_image_id, x, y, width, height, amplification);

    [McpServerTool(Name = "game_wait_for", ReadOnly = true), Description("Wait up to 120 seconds for the running game to reach a map, an active client, a server state, a frame number, or a completed command ID.")]
    public static Task<string> GameWaitFor([Description("One of map_name, client_active, server_running, frame_advanced, or command_executed.")] string condition,
        [Description("Expected map name or true/false for server_running; unused for the other conditions.")] string? value = null,
        [Description("Command ID returned by game_command, required for command_executed.")] long? command_id = null,
        [Description("Timeout in milliseconds, from 1 to 30000.")] int timeout_ms = 10000,
        [Description("Optional PID when more than one game process is running.")] int? process_id = null)
        => GameBridge.WaitForAsync(condition, value, command_id, timeout_ms, process_id);
}

internal static class GameBridge
{
    internal static Process[] GetLiveGameProcesses()
    {
        var live = new List<Process>();
        foreach (var process in Process.GetProcessesByName("KisakCOD-Unified"))
        {
            try
            {
                if (!process.HasExited)
                {
                    live.Add(process);
                    continue;
                }
            }
            catch (InvalidOperationException) { }
            process.Dispose();
        }
        return live.ToArray();
    }
    private const string PipePrefix = "JohnShootsgood.GameControl.";

    public static async Task<string> StatusAsync(int? processId) => await RequestAsync("status", processId);

    public static async Task<CallToolResult> CaptureAsync(int? processId, string targetName = "final_composed_color",
        int? cropX = null, int? cropY = null, int? cropWidth = null, int? cropHeight = null, string? outputPath = null)
    {
        if (!string.Equals(targetName, "final_composed_color", StringComparison.Ordinal))
            return TextResult(JsonSerializer.Serialize(new { captureSucceeded = false, requestedTarget = targetName, availableTargets = new[] { "final_composed_color" }, error = "The requested target is not registered by this renderer build." }));
        var cropRequested = cropX is not null || cropY is not null || cropWidth is not null || cropHeight is not null;
        if (cropRequested && (cropX is null || cropY is null || cropWidth is null || cropHeight is null || cropWidth <= 0 || cropHeight <= 0))
            return TextResult("{\"captureSucceeded\":false,\"error\":\"Provide a complete crop rectangle with positive width and height.\"}");
        var targets = FindTargets(processId);
        if (targets.Count != 1)
        {
            var message = targets.Count == 0
                ? "No running unified game process is available."
                : "More than one game process is running; specify process_id.";
            return TextResult(JsonSerializer.Serialize(new { captureSucceeded = false, error = message }));
        }

        try
        {
            using var pipe = await ConnectPipeAsync(targets[0].Id);
            using var captureTimeout = new CancellationTokenSource(TimeSpan.FromSeconds(20));
            await pipe.WriteAsync("capture\n"u8.ToArray(), captureTimeout.Token);
            await pipe.FlushAsync(captureTimeout.Token);

            var headerBytes = new List<byte>(256);
            var oneByte = new byte[1];
            while (headerBytes.Count < 4096)
            {
                var read = await pipe.ReadAsync(oneByte.AsMemory(), captureTimeout.Token);
                if (read == 0)
                    throw new IOException("game closed the capture pipe before returning metadata");
                if (oneByte[0] == (byte)'\n')
                    break;
                if (oneByte[0] != (byte)'\r')
                    headerBytes.Add(oneByte[0]);
            }
            if (headerBytes.Count == 4096)
                throw new IOException("capture metadata exceeded its 4 KB limit");

            using var header = JsonDocument.Parse(headerBytes.ToArray());
            var root = header.RootElement;
            if (!root.TryGetProperty("captureSucceeded", out var success) || !success.GetBoolean())
                return TextResult(Encoding.UTF8.GetString(headerBytes.ToArray()));

            var width = root.GetProperty("width").GetInt32();
            var height = root.GetProperty("height").GetInt32();
            var byteLength = root.GetProperty("byteLength").GetInt32();
            if (width < 1 || height < 1 || width > 1920 || height > 1080 || byteLength != checked(width * height * 4))
                throw new IOException("renderer returned invalid capture dimensions");

            var bgra = new byte[byteLength];
            await pipe.ReadExactlyAsync(bgra, captureTimeout.Token);
            var captureId = root.GetProperty("captureId").GetUInt64();
            var frameNumber = root.GetProperty("frameNumber").GetUInt32();
            var mapName = root.GetProperty("mapName").GetString() ?? string.Empty;
            var renderStage = root.GetProperty("renderStage").GetString() ?? "unknown";
            var capturedAtUtc = DateTimeOffset.UtcNow;
            var imageId = CaptureStore.NextId();
            string? artifactPath = null;
            if (GameProcessManager.TryGetOwnedSessionDirectory(targets[0].Id, out var sessionId, out var sessionDirectory))
            {
                var artifactDirectory = Path.Combine(sessionDirectory, "artifacts");
                Directory.CreateDirectory(artifactDirectory);
                artifactPath = Path.Combine(artifactDirectory, $"capture_{imageId:D6}_frame_{frameNumber:D8}.png");
                await File.WriteAllBytesAsync(artifactPath, EncodePng(bgra, width, height), captureTimeout.Token);
            }
            CaptureStore.Add(new CapturedFrame(imageId, targets[0].Id, captureId, width, height, bgra, mapName,
                frameNumber, renderStage, capturedAtUtc, artifactPath, sessionId));

            var outputPixels = bgra;
            var outputWidth = width;
            var outputHeight = height;
            if (cropRequested)
            {
                if (cropX!.Value < 0 || cropY!.Value < 0 || cropX.Value + cropWidth!.Value > width || cropY.Value + cropHeight!.Value > height)
                    return TextResult(JsonSerializer.Serialize(new { captureSucceeded = false, imageId, width, height, error = "Crop rectangle falls outside the captured frame." }));
                outputPixels = GameImageAnalysis.Crop(bgra, width, height, cropX.Value, cropY.Value, cropWidth.Value, cropHeight.Value);
                outputWidth = cropWidth.Value;
                outputHeight = cropHeight.Value;
            }
            var png = cropRequested ? EncodePng(outputPixels, outputWidth, outputHeight) : EncodePng(bgra, width, height);
            if (!string.IsNullOrWhiteSpace(outputPath))
            {
                var fullOutputPath = Path.GetFullPath(outputPath);
                Directory.CreateDirectory(Path.GetDirectoryName(fullOutputPath)!);
                await File.WriteAllBytesAsync(fullOutputPath, png, captureTimeout.Token);
                artifactPath = fullOutputPath;
            }
            var metadata = JsonSerializer.Serialize(new
            {
                imageId,
                processId = targets[0].Id,
                captureId,
                width = outputWidth,
                height = outputHeight,
                sourceWidth = width,
                sourceHeight = height,
                crop = cropRequested ? new { x = cropX, y = cropY, width = outputWidth, height = outputHeight } : null,
                format = "image/png",
                sourceFormat = root.GetProperty("format").GetString(),
                targetName,
                frameNumber,
                mapName,
                renderStage,
                artifactPath,
                capturedAtUtc
            });
            return new CallToolResult
            {
                Content = new List<ContentBlock>
                {
                    ImageContentBlock.FromBytes(png, "image/png"),
                    new TextContentBlock { Text = metadata }
                }
            };
        }
        catch (Exception ex) when (ex is IOException or TimeoutException or UnauthorizedAccessException or OperationCanceledException or JsonException)
        {
            return TextResult(JsonSerializer.Serialize(new { captureSucceeded = false, processId = targets[0].Id, error = ex.Message }));
        }
    }

    private static CallToolResult TextResult(string text) => new()
    {
        Content = new List<ContentBlock> { new TextContentBlock { Text = text } }
    };

    internal static byte[] EncodePng(byte[] bgra, int width, int height)
    {
        using var output = new MemoryStream();
        output.Write(new byte[] { 137, 80, 78, 71, 13, 10, 26, 10 });

        var header = new byte[13];
        WriteBigEndian(header, 0, (uint)width);
        WriteBigEndian(header, 4, (uint)height);
        header[8] = 8;
        header[9] = 6;
        WritePngChunk(output, "IHDR", header);

        using var compressed = new MemoryStream();
        using (var zlib = new ZLibStream(compressed, CompressionLevel.Fastest, leaveOpen: true))
        {
            var rgbaRow = new byte[width * 4 + 1];
            for (var y = 0; y < height; y++)
            {
                rgbaRow[0] = 0;
                var sourceRow = y * width * 4;
                for (var x = 0; x < width; x++)
                {
                    var source = sourceRow + x * 4;
                    var destination = 1 + x * 4;
                    rgbaRow[destination] = bgra[source + 2];
                    rgbaRow[destination + 1] = bgra[source + 1];
                    rgbaRow[destination + 2] = bgra[source];
                    rgbaRow[destination + 3] = bgra[source + 3];
                }
                zlib.Write(rgbaRow);
            }
        }
        WritePngChunk(output, "IDAT", compressed.ToArray());
        WritePngChunk(output, "IEND", Array.Empty<byte>());
        return output.ToArray();
    }

    private static void WritePngChunk(Stream stream, string type, byte[] data)
    {
        var typeBytes = Encoding.ASCII.GetBytes(type);
        Span<byte> length = stackalloc byte[4];
        WriteBigEndian(length, 0, (uint)data.Length);
        stream.Write(length);
        stream.Write(typeBytes);
        stream.Write(data);

        var crc = 0xffffffffu;
        foreach (var value in typeBytes.Concat(data))
        {
            crc ^= value;
            for (var bit = 0; bit < 8; bit++)
                crc = (crc & 1) != 0 ? (crc >> 1) ^ 0xedb88320u : crc >> 1;
        }
        Span<byte> checksum = stackalloc byte[4];
        WriteBigEndian(checksum, 0, ~crc);
        stream.Write(checksum);
    }

    private static void WriteBigEndian(Span<byte> target, int offset, uint value)
    {
        target[offset] = (byte)(value >> 24);
        target[offset + 1] = (byte)(value >> 16);
        target[offset + 2] = (byte)(value >> 8);
        target[offset + 3] = (byte)value;
    }

    public static async Task<string> RequestAsync(string request, int? processId)
    {
        var targets = FindTargets(processId);
        if (targets.Count == 0)
            return JsonSerializer.Serialize(new { online = false, message = "No running KisakCOD-Unified process is available. Start the game explicitly, then reconnect." });
        if (targets.Count > 1)
            return JsonSerializer.Serialize(new { online = false, message = "More than one game process is running; specify process_id.", processes = targets.Select(t => new { processId = t.Id, executablePath = t.Path }) });

        try
        {
            using var pipe = await ConnectPipeAsync(targets[0].Id);
            using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(10));
            using var writer = new StreamWriter(pipe, new System.Text.UTF8Encoding(false), leaveOpen: true) { AutoFlush = true };
            using var reader = new StreamReader(pipe, System.Text.Encoding.UTF8, false, leaveOpen: true);
            await writer.WriteLineAsync(request.AsMemory(), timeout.Token);
            var response = await reader.ReadLineAsync(timeout.Token);
            response ??= "{\"error\":\"game pipe closed without a response\"}";
            if (request == "status")
                GameProcessManager.RecordStatus(targets[0].Id, response);
            return response;
        }
        catch (Exception ex) when (ex is IOException or TimeoutException or UnauthorizedAccessException or OperationCanceledException)
        {
            return JsonSerializer.Serialize(new { online = false, processId = targets[0].Id, message = $"Game process is present but its control pipe is unavailable: {ex.Message}" });
        }
    }

    private static async Task<NamedPipeClientStream> ConnectPipeAsync(int processId)
    {
        Exception? lastError = null;
        for (var attempt = 1; attempt <= 3; attempt++)
        {
            var pipe = new NamedPipeClientStream(".", PipePrefix + processId, PipeDirection.InOut, PipeOptions.Asynchronous);
            try
            {
                using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(2));
                await pipe.ConnectAsync(timeout.Token);
                return pipe;
            }
            catch (Exception ex) when (ex is IOException or TimeoutException or UnauthorizedAccessException or OperationCanceledException)
            {
                lastError = ex;
                pipe.Dispose();
                if (attempt < 3)
                    await Task.Delay(100 * attempt);
            }
        }
        throw new IOException($"Could not connect to the game named pipe after 3 bounded attempts: {lastError?.Message}", lastError);
    }

    public static async Task<string> DiscoverAsync()
    {
        var targets = FindTargets(null);
        var items = new List<object>();
        foreach (var target in targets)
        {
            var startTimeUtc = (DateTimeOffset?)null;
            try { using var process = Process.GetProcessById(target.Id); startTimeUtc = process.StartTime.ToUniversalTime(); }
            catch (Exception ex) when (ex is ArgumentException or InvalidOperationException or System.ComponentModel.Win32Exception) { }
            var info = await RequestAsync("info", target.Id);
            var status = await RequestAsync("status", target.Id);
            items.Add(new { processId = target.Id, executablePath = target.Path, startTimeUtc, info = JsonDocument.Parse(info).RootElement.Clone(), status = JsonDocument.Parse(status).RootElement.Clone() });
        }
        return JsonSerializer.Serialize(new { count = items.Count, processes = items });
    }

    public static async Task<string> WaitForAsync(string condition, string? value, long? commandId, int timeoutMs, int? processId)
    {
        if (timeoutMs is < 1 or > 120000)
            return "{\"error\":\"timeout_ms must be between 1 and 120000\"}";
        if (condition is not ("map_name" or "client_active" or "server_running" or "frame_advanced" or "command_executed"))
            return "{\"error\":\"condition must be map_name, client_active, server_running, frame_advanced, or command_executed\"}";
        if (condition == "command_executed" && (commandId is null || commandId.Value <= 0))
            return "{\"error\":\"command_id is required for command_executed\"}";
        var firstJson = await RequestAsync("status", processId);
        using var first = JsonDocument.Parse(firstJson);
        var initialFrame = first.RootElement.TryGetProperty("frameNumber", out var frame) ? frame.GetUInt32() : 0;
        var until = Stopwatch.StartNew();
        do
        {
            var json = await RequestAsync("status", processId);
            using var status = JsonDocument.Parse(json);
            var root = status.RootElement;
            var satisfied = condition switch
            {
                "map_name" => root.TryGetProperty("mapName", out var map) && string.Equals(map.GetString(), value, StringComparison.OrdinalIgnoreCase),
                "client_active" => root.TryGetProperty("clientActive", out var clientActive) && bool.TryParse(value, out var expectedClientActive) && clientActive.GetBoolean() == expectedClientActive,
                "server_running" => root.TryGetProperty("serverRunning", out var server) && bool.TryParse(value, out var expected) && server.GetBoolean() == expected,
                "frame_advanced" => root.TryGetProperty("frameNumber", out var currentFrame) && currentFrame.GetUInt32() > initialFrame,
                "command_executed" => root.TryGetProperty("lastCompletedCommandId", out var completed) && completed.GetInt64() >= commandId!.Value,
                _ => false
            };
            if (satisfied)
                return JsonSerializer.Serialize(new { reached = true, condition, value, commandId, status = root.Clone() });
            if (root.TryGetProperty("online", out var online) && !online.GetBoolean())
                return JsonSerializer.Serialize(new { reached = false, condition, message = "The game disconnected while waiting.", status = root.Clone() });
            await Task.Delay(200);
        } while (until.ElapsedMilliseconds < timeoutMs);
        return JsonSerializer.Serialize(new { reached = false, condition, value, commandId, timeoutMs, message = "Condition was not reached before timeout." });
    }

    private static List<GameProcess> FindTargets(int? processId)
    {
        var matches = new List<GameProcess>();
        foreach (var process in GameBridge.GetLiveGameProcesses())
        {
            using (process)
            {
                if (processId is not null && process.Id != processId.Value)
                    continue;
                try
                {
                    var path = process.MainModule?.FileName;
                    if (string.IsNullOrWhiteSpace(path) || !string.Equals(Path.GetFileName(path), "KisakCOD-Unified.exe", StringComparison.OrdinalIgnoreCase))
                        continue;
                    matches.Add(new GameProcess(process.Id, path));
                }
                catch (Exception ex) when (ex is InvalidOperationException or System.ComponentModel.Win32Exception or NotSupportedException)
                {
                }
            }
        }
        return matches;
    }

    private sealed record GameProcess(int Id, string Path);
}

internal static class GameProcessManager
{
    private const string BuildRoot = @"C:\CODmashup\Build\JohnShootsgood";
    private const string SessionRoot = @"C:\CODmashup\Build\JohnShootsgood\mcp-sessions";
    private static readonly System.Collections.Concurrent.ConcurrentDictionary<string, OwnedSession> Sessions = new(StringComparer.OrdinalIgnoreCase);
    private static readonly System.Collections.Concurrent.ConcurrentDictionary<string, PersistedSession> PersistedSessions = new(StringComparer.OrdinalIgnoreCase);

    private static void CopySharedSettings(string sourceHome, string targetHome)
    {
        var source = Path.Combine(sourceHome, "shared_settings.cfg");
        if (!File.Exists(source))
            return;

        Directory.CreateDirectory(targetHome);
        File.Copy(source, Path.Combine(targetHome, "shared_settings.cfg"), overwrite: true);
    }

    private static string? ReadSharedSetting(string home, string name)
    {
        var path = Path.Combine(home, "shared_settings.cfg");
        if (!File.Exists(path))
            return null;

        foreach (var line in File.ReadLines(path))
        {
            var separator = line.IndexOf('=');
            if (separator <= 0 || !string.Equals(line[..separator].Trim(), name, StringComparison.OrdinalIgnoreCase))
                continue;
            var value = line[(separator + 1)..].Trim();
            if (value.Length > 0)
                return value;
        }
        return null;
    }

    static GameProcessManager() => RecoverOwnedSessions();

    public static async Task<string> LaunchAsync(string executablePath, string map, string cod4Root,
        string wawRoot, string expectedRuntimeDll, string? resolution, bool backgroundAutomation, string? requestedHomePath,
        string? initialCampaignConfiguration = null, bool localDevelopmentSession = false)
    {
        try
        {
            var exe = Path.GetFullPath(executablePath);
            var buildRoot = Path.GetFullPath(BuildRoot) + Path.DirectorySeparatorChar;
            if (!exe.StartsWith(buildRoot, StringComparison.OrdinalIgnoreCase) ||
                exe.Contains(@"\actor-release\", StringComparison.OrdinalIgnoreCase) ||
                !string.Equals(Path.GetFileName(exe), "KisakCOD-Unified.exe", StringComparison.OrdinalIgnoreCase) ||
                !File.Exists(exe))
                return JsonSerializer.Serialize(new { launched = false, error = "executable_path must identify a development KisakCOD-Unified.exe under Build\\JohnShootsgood; actor-release is protected." });
            if (!System.Text.RegularExpressions.Regex.IsMatch(map, "^[a-z0-9_]{1,63}$", System.Text.RegularExpressions.RegexOptions.IgnoreCase))
                return JsonSerializer.Serialize(new { launched = false, error = "map must contain only letters, digits, and underscores." });
            bool t5Inspection = string.Equals(map, "t5_world_inspection", StringComparison.OrdinalIgnoreCase);
            if (t5Inspection && !backgroundAutomation)
                return JsonSerializer.Serialize(new { launched = false, error = "T5 inspection launch requires background automation." });
            var cod4 = Path.GetFullPath(cod4Root);
            var waw = Path.GetFullPath(wawRoot);
            if (!File.Exists(Path.Combine(cod4, "localization.txt")) ||
                !Directory.Exists(Path.Combine(waw, "zone", "english")))
                return JsonSerializer.Serialize(new { launched = false, error = "cod4_root and waw_root must be readable retail content roots." });
            if (!string.Equals(expectedRuntimeDll, "KisakCOD-MpRuntime.dll", StringComparison.OrdinalIgnoreCase))
                return JsonSerializer.Serialize(new { launched = false, error = "Unified builds support KisakCOD-MpRuntime.dll as the sole gameplay runtime." });
            var activeDll = new { name = "KisakCOD-MpRuntime.dll", path = Path.Combine(Path.GetDirectoryName(exe)!, "KisakCOD-MpRuntime.dll") };
            var retiredSpDll = Path.Combine(Path.GetDirectoryName(exe)!, "KisakCOD-SpRuntime.dll");
            if (!File.Exists(activeDll.path) || File.Exists(retiredSpDll))
                return JsonSerializer.Serialize(new { launched = false, error = "The selected development deployment must contain KisakCOD-MpRuntime.dll and must not contain KisakCOD-SpRuntime.dll." });
            var runtimeIdentity = Convert.ToHexString(SHA256.HashData(await File.ReadAllBytesAsync(activeDll.path)));
            var legacyPersistentHome = Path.GetFullPath(Path.Combine(BuildRoot, "unified", "mp-only-20261122", "home"));
            var currentPersistentHome = Path.GetFullPath(Path.Combine(BuildRoot, "..", "..", "Runtime", "JohnShootsgood", "home"));
            var effectiveResolution = string.IsNullOrWhiteSpace(resolution)
                ? ReadSharedSetting(currentPersistentHome, "r_mode") ?? "1280x720"
                : resolution;
            if (!System.Text.RegularExpressions.Regex.IsMatch(effectiveResolution, "^[0-9]{3,4}x[0-9]{3,4}$"))
                return JsonSerializer.Serialize(new { launched = false, error = "resolution must use WIDTHxHEIGHT, for example 1280x720." });
            var existing = GameBridge.GetLiveGameProcesses();
            if (existing.Length > 0)
            {
                var identities = existing.Select(p => { try { return new { processId = p.Id, executablePath = p.MainModule?.FileName }; } catch { return new { processId = p.Id, executablePath = (string?)null }; } }).ToArray();
                foreach (var existingProcess in existing) existingProcess.Dispose();
                return JsonSerializer.Serialize(new { launched = false, error = "A KisakCOD-Unified process is already running; refusing to create a competing test session.", processes = identities });
            }

            var sessionId = Guid.NewGuid().ToString("D");
            var sessionToken = sessionId;
            var sessionDir = Path.Combine(SessionRoot, sessionId);
            var isolatedHome = Path.Combine(sessionDir, "home");
            var home = string.IsNullOrWhiteSpace(requestedHomePath) ? isolatedHome : Path.GetFullPath(requestedHomePath);
            if (!string.Equals(home, isolatedHome, StringComparison.OrdinalIgnoreCase) &&
                !string.Equals(home, legacyPersistentHome, StringComparison.OrdinalIgnoreCase) &&
                !string.Equals(home, currentPersistentHome, StringComparison.OrdinalIgnoreCase))
                return JsonSerializer.Serialize(new { launched = false, error = "home_path may select only the current JSG persistent home, the legacy MP-only home, or an isolated MCP session home." });
            var logs = Path.Combine(sessionDir, "logs");
            Directory.CreateDirectory(home);
            Directory.CreateDirectory(logs);
            if (string.Equals(home, isolatedHome, StringComparison.OrdinalIgnoreCase))
                CopySharedSettings(currentPersistentHome, home);
            var start = new ProcessStartInfo(exe)
            {
                WorkingDirectory = cod4,
                UseShellExecute = false,
                CreateNoWindow = false,
                // Background automation uses the runtime's SW_SHOWNOACTIVATE
                // path to reveal the game and console. A normal startup show
                // command can activate a top-level window before that path is
                // initialized, despite the runtime's no-activate window style.
                WindowStyle = backgroundAutomation ? ProcessWindowStyle.Hidden : ProcessWindowStyle.Normal
            };
            start.Environment["KISAK_CRASH_DIRECTORY"] = logs;
            if (backgroundAutomation)
            {
                start.ArgumentList.Add("--background-automation");
                start.ArgumentList.Add("--mcp-session");
                start.ArgumentList.Add(sessionToken);
            }
            if (localDevelopmentSession)
                start.ArgumentList.Add("--local-dev-control");
            start.ArgumentList.Add("--basepath");
            start.ArgumentList.Add(cod4);
            start.ArgumentList.Add("--wawpath");
            start.ArgumentList.Add(waw);
            start.ArgumentList.Add("--homepath");
            start.ArgumentList.Add(home);
            start.ArgumentList.Add("--resolution");
            start.ArgumentList.Add(effectiveResolution);
            if (!string.IsNullOrWhiteSpace(initialCampaignConfiguration))
            {
                start.ArgumentList.Add("--coopmap");
                start.ArgumentList.Add(map);
                start.ArgumentList.Add("--campaign-config");
                start.ArgumentList.Add(initialCampaignConfiguration);
            }
            var desktopBefore = DesktopIsolation.Capture();
            var process = Process.Start(start);
            if (process is null)
                return JsonSerializer.Serialize(new { launched = false, error = "Windows did not create the game process." });
            var record = new OwnedSession(sessionId, sessionToken, process, Path.GetFullPath(exe), process.StartTime.ToUniversalTime(), sessionDir, expectedRuntimeDll, runtimeIdentity, map, backgroundAutomation, localDevelopmentSession);
            Sessions[sessionId] = record;
            process.Exited += (_, _) => RecordProcessExit(record);
            process.EnableRaisingEvents = true;
            PersistSessionManifest(record);

            string? initialStatus = null;
            var wait = Stopwatch.StartNew();
            while (wait.Elapsed < TimeSpan.FromSeconds(90) && !process.HasExited)
            {
                initialStatus = await GameBridge.RequestAsync("status", process.Id);
                if (initialStatus.Contains("\"online\":true", StringComparison.Ordinal))
                    break;
                await Task.Delay(250);
            }
            string? initialMapCommand = null;
            string? initialMapCommandWait = null;
            long? initialMapCommandId = null;
            var startupFrameWait = process.HasExited
                ? "{\"reached\":false,\"message\":\"The game exited before its first frame.\"}"
                : await GameBridge.WaitForAsync("frame_advanced", null, null, 30000, process.Id);
            using (var frameWait = JsonDocument.Parse(startupFrameWait))
            {
                if (initialCampaignConfiguration is null && !process.HasExited
                    && frameWait.RootElement.TryGetProperty("reached", out var frameReached) && frameReached.GetBoolean())
                {
                    var t4MapFastfile = Path.Combine(waw, "zone", "english", map + ".ff");
                    var initialMapVerb = File.Exists(t4MapFastfile) ? "wawmap " : "map ";
                    initialMapCommand = await GameBridge.RequestAsync("command\t" + (t5Inspection ? "jsg_t5_world_load mp_nuked" : initialMapVerb + map), process.Id);
                    using var mapRequest = JsonDocument.Parse(initialMapCommand);
                    if (mapRequest.RootElement.TryGetProperty("accepted", out var accepted) && accepted.GetBoolean() &&
                        mapRequest.RootElement.TryGetProperty("commandId", out var commandIdValue))
                    {
                        initialMapCommandId = commandIdValue.GetInt64();
                        initialMapCommandWait = await GameBridge.WaitForAsync("command_executed", null, initialMapCommandId, 30000, process.Id);
                    }
                }
            }
            initialStatus = await GameBridge.RequestAsync("status", process.Id);
            bool? d3dDeviceAvailable = null;
            uint d3dDeviceType = 0;
            try
            {
                using var statusDocument = JsonDocument.Parse(initialStatus);
                if (statusDocument.RootElement.TryGetProperty("d3dDeviceAvailable", out var deviceAvailable))
                    d3dDeviceAvailable = deviceAvailable.GetBoolean();
                if (statusDocument.RootElement.TryGetProperty("d3dDeviceType", out var deviceType))
                    d3dDeviceType = deviceType.GetUInt32();
            }
            catch (JsonException) { }
            var desktopAfter = DesktopIsolation.Capture(process.Id);
            return JsonSerializer.Serialize(new
            {
                launched = !process.HasExited,
                processId = process.Id,
                sessionId,
                executablePath = exe,
                launchArguments = start.ArgumentList.ToArray(),
                workingDirectory = cod4,
                homePath = home,
                loggingDirectory = logs,
                initialMap = map,
                backgroundAutomation,
                localDevelopmentSession,
                initialMapCommandId,
                initialMapCommand,
                initialMapCommandWait,
                runtimeDll = new { name = expectedRuntimeDll, sha256 = runtimeIdentity, identityVerifiedAtLaunch = true },
                gpuRenderingAvailable = d3dDeviceAvailable is null ? (bool?)null : d3dDeviceAvailable.Value && d3dDeviceType == 1,
                d3dDeviceAvailable,
                d3dDeviceType,
                desktopIsolation = new
                {
                    foregroundWindowBefore = desktopBefore.ForegroundWindow,
                    foregroundProcessBefore = desktopBefore.ForegroundProcessId,
                    foregroundWindowAfter = desktopAfter.ForegroundWindow,
                    foregroundProcessAfter = desktopAfter.ForegroundProcessId,
                    foregroundUnchangedAtObservation = desktopBefore.ForegroundWindow == desktopAfter.ForegroundWindow,
                    gameIsForeground = desktopAfter.GameIsForeground,
                    gameWindowVisible = desktopAfter.WindowVisible,
                    gameWindowMinimized = desktopAfter.WindowMinimized,
                    gameHasNoActivateStyle = desktopAfter.GameHasNoActivateStyle,
                    cursorPositionBefore = new { x = desktopBefore.CursorX, y = desktopBefore.CursorY },
                    cursorPositionAfter = new { x = desktopAfter.CursorX, y = desktopAfter.CursorY },
                    cursorUnchangedAtObservation = desktopBefore.CursorX == desktopAfter.CursorX && desktopBefore.CursorY == desktopAfter.CursorY,
                    clipRectBefore = desktopBefore.ClipRect,
                    clipRectAfter = desktopAfter.ClipRect,
                    clipRectUnchangedAtObservation = desktopBefore.ClipRect == desktopAfter.ClipRect,
                    cursorClippedBefore = desktopBefore.CursorClipped,
                    cursorClippedAfter = desktopAfter.CursorClipped
                },
                mcpOwned = true,
                session = process.HasExited ? "exited" : initialStatus is not null && initialStatus.Contains("\"online\":true", StringComparison.Ordinal) ? "control_pipe_ready" : "starting",
                initialStatus,
                processExitCode = process.HasExited ? process.ExitCode : (int?)null,
                failureLogPath = Path.Combine(home, "unified_runtime.log"),
                crashArtifactDirectory = logs
            });
        }
        catch (Exception ex) when (ex is ArgumentException or IOException or UnauthorizedAccessException or Win32Exception or InvalidOperationException or System.Security.SecurityException)
        {
            return JsonSerializer.Serialize(new { launched = false, error = ex.Message });
        }
    }

    public static async Task<string> ShutdownAsync(string sessionId)
    {
        if (string.IsNullOrWhiteSpace(sessionId) || !Sessions.TryGetValue(sessionId, out var session))
            return JsonSerializer.Serialize(new { shutdown = false, error = "session_id is not owned by this MCP helper." });
        try
        {
            if (session.Process.HasExited)
            {
                RefreshExitState(session);
                return JsonSerializer.Serialize(new { shutdown = true, graceful = true, alreadyExited = true, processId = session.Process.Id, sessionId, exitCode = session.Process.ExitCode });
            }
            if (!VerifyIdentity(session))
                return JsonSerializer.Serialize(new { shutdown = false, graceful = false, processId = session.Process.Id, sessionId, error = "Owned process identity no longer matches; no shutdown signal or termination was sent." });
            session.ShutdownRequested = true;
            string response;
            bool accepted;
            if (session.BackgroundAutomation)
            {
                response = await GameBridge.RequestAsync("shutdown\t" + session.Token, session.Process.Id);
                using var parsed = JsonDocument.Parse(response);
                accepted = parsed.RootElement.TryGetProperty("accepted", out var acceptedValue) && acceptedValue.GetBoolean();
            }
            else
            {
                accepted = session.Process.CloseMainWindow();
                response = JsonSerializer.Serialize(new { accepted, method = "CloseMainWindow" });
            }
            if (accepted)
            {
                try { await session.Process.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(10)); }
                catch (TimeoutException) { }
            }
            var forced = false;
            if (!session.Process.HasExited && VerifyIdentity(session))
            {
                session.Process.Kill(entireProcessTree: false);
                forced = true;
                try { await session.Process.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(5)); }
                catch (TimeoutException) { }
            }
            return JsonSerializer.Serialize(new { shutdown = session.Process.HasExited, graceful = accepted && !forced, forcedTermination = forced, processId = session.Process.Id, sessionId, exitCode = session.Process.HasExited ? session.Process.ExitCode : (int?)null, response });
        }
        catch (Exception ex) when (ex is IOException or TimeoutException or Win32Exception or InvalidOperationException or JsonException)
        {
            return JsonSerializer.Serialize(new { shutdown = false, sessionId, processId = session.Process.Id, error = ex.Message });
        }
    }

    public static Task<string> CrashReportAsync(string sessionId)
    {
        if (string.IsNullOrWhiteSpace(sessionId))
            return Task.FromResult("{\"available\":false,\"error\":\"session_id is not owned by this MCP helper.\"}");
        PersistedSession? reportSession = null;
        if (Sessions.TryGetValue(sessionId, out var session))
        {
            RefreshExitState(session);
            reportSession = ToPersistedSession(session);
        }
        else if (!PersistedSessions.TryGetValue(sessionId, out reportSession) &&
                 !TryReadPersistedSession(sessionId, out reportSession))
        {
            return Task.FromResult("{\"available\":false,\"error\":\"session_id is not owned by this MCP helper.\"}");
        }
        var resolvedSession = reportSession!;
        PersistedSessions[resolvedSession.Id] = resolvedSession;
        var runtimeLogPath = Path.Combine(resolvedSession.SessionDirectory, "home", "unified_runtime.log");
        var exitReportPath = Path.Combine(resolvedSession.SessionDirectory, "exit_report.json");
        var artifactDirectory = Path.Combine(resolvedSession.SessionDirectory, "logs");
        var dumps = Directory.Exists(artifactDirectory)
            ? Directory.EnumerateFiles(artifactDirectory, "*.*", SearchOption.TopDirectoryOnly)
                .Where(path => Path.GetExtension(path).Equals(".dmp", StringComparison.OrdinalIgnoreCase) ||
                    Path.GetExtension(path).Equals(".mdmp", StringComparison.OrdinalIgnoreCase))
                .Select(path => new { path, length = new FileInfo(path).Length, lastWriteTimeUtc = File.GetLastWriteTimeUtc(path) })
                .ToArray()
            : Array.Empty<object>();
        var crashReports = Directory.Exists(artifactDirectory)
            ? Directory.EnumerateFiles(artifactDirectory, "crash-*.json", SearchOption.TopDirectoryOnly)
                .OrderByDescending(File.GetLastWriteTimeUtc)
                .Select(path => new { path, report = ReadJsonArtifact(path) })
                .ToArray()
            : Array.Empty<object>();
        var consoleLogPath = FindPersistentConsoleLog(resolvedSession.SessionDirectory);
        var logLines = ReadLastLinesShared(runtimeLogPath, 100);
        return Task.FromResult(JsonSerializer.Serialize(new
        {
            available = true,
            sessionId = resolvedSession.Id,
            processId = resolvedSession.ProcessId,
            executablePath = resolvedSession.ExecutablePath,
            processStartTimeUtc = resolvedSession.StartTimeUtc,
            initialMap = resolvedSession.Map,
            processExited = resolvedSession.ProcessExited,
            exitCode = resolvedSession.ExitCode,
            exitedAtUtc = resolvedSession.ExitedAtUtc,
            exitClassification = resolvedSession.ProcessExited
                ? resolvedSession.ShutdownRequested ? "mcp_requested_shutdown" : resolvedSession.ExitCode == 0 ? "unrequested_exit_zero_status" : resolvedSession.ExitCode is null ? "unrequested_exit_details_unavailable" : "abnormal_nonzero_exit"
                : "still_running",
            lastKnownStatus = resolvedSession.LastKnownStatus,
            runtimeLogPath,
            recentRuntimeLogLines = logLines,
            crashArtifactDirectory = artifactDirectory,
            nativeCrashReports = crashReports,
            minidumps = dumps,
            minidumpCollectionConfigured = true,
            completeConsoleLogAvailable = consoleLogPath is not null,
            consoleLogPath,
            consoleLogBytes = consoleLogPath is not null ? new FileInfo(consoleLogPath).Length : (long?)null,
            symbolizationStatus = crashReports.Length > 0 ? "native_exception_stack_saved; source lines require matching Release PDBs" : "no_unhandled_native_exception_report",
            exitReportPath = File.Exists(exitReportPath) ? exitReportPath : null
        }));
    }

    public static async Task<string> ReadLogsAsync(long cursor, int lineLimit, int? processId)
    {
        // The OS may reuse a PID after an old MCP session exits. Resolve the
        // home path through the live process pipe before consulting persisted
        // session manifests, which can otherwise point at that older process.
        var infoText = await GameBridge.RequestAsync("info", processId);
        try
        {
            using var info = JsonDocument.Parse(infoText);
            if (info.RootElement.TryGetProperty("homePath", out var homeElement)
                && homeElement.ValueKind == JsonValueKind.String
                && !string.IsNullOrWhiteSpace(homeElement.GetString()))
            {
                var liveConsolePath = FindPersistentConsoleLogInHome(homeElement.GetString()!);
                if (liveConsolePath is not null)
                    return await ReadPersistentLogChunkAsync(liveConsolePath, cursor, lineLimit);
            }
        }
        catch (JsonException) { }

        var matchingSessions = Sessions.Values
            .Where(session => processId is null || session.Process.Id == processId.Value)
            .Where(session => !session.Process.HasExited || processId is not null)
            .ToArray();
        if (matchingSessions.Length == 1)
        {
            var consolePath = FindPersistentConsoleLog(matchingSessions[0].SessionDirectory);
            if (consolePath is not null)
                return await ReadPersistentLogChunkAsync(consolePath, cursor, lineLimit);
        }
        if (processId is not null)
        {
            var recovered = PersistedSessions.Values.Where(session => session.ProcessId == processId.Value).ToArray();
            if (recovered.Length == 1)
            {
                var consolePath = FindPersistentConsoleLog(recovered[0].SessionDirectory);
                if (consolePath is not null)
                    return await ReadPersistentLogChunkAsync(consolePath, cursor, lineLimit);
            }
        }
        return await GameBridge.RequestAsync($"logs\t{cursor}\t{lineLimit}", processId);
    }

    private static string? FindPersistentConsoleLog(string sessionDirectory)
    {
        return FindPersistentConsoleLogInHome(Path.Combine(sessionDirectory, "home"));
    }

    private static string? FindPersistentConsoleLogInHome(string home)
    {
        if (!Directory.Exists(home))
            return null;
        try
        {
            return Directory.EnumerateFiles(home, "console_mp.log", SearchOption.AllDirectories)
                .OrderByDescending(File.GetLastWriteTimeUtc)
                .FirstOrDefault();
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            return null;
        }
    }

    private static string[] ReadLastLinesShared(string path, int lineLimit)
    {
        if (!File.Exists(path))
            return Array.Empty<string>();
        try
        {
            using var stream = new FileStream(path, FileMode.Open, FileAccess.Read,
                FileShare.ReadWrite | FileShare.Delete, 4096, FileOptions.SequentialScan);
            using var reader = new StreamReader(stream, Encoding.UTF8, detectEncodingFromByteOrderMarks: true);
            var lines = new Queue<string>(lineLimit);
            while (reader.ReadLine() is { } line)
            {
                if (lines.Count == lineLimit)
                    lines.Dequeue();
                lines.Enqueue(line);
            }
            return lines.ToArray();
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            return Array.Empty<string>();
        }
    }

    private static async Task<string> ReadPersistentLogChunkAsync(string path, long cursor, int lineLimit)
    {
        try
        {
            await using var stream = new FileStream(path, FileMode.Open, FileAccess.Read,
                FileShare.ReadWrite | FileShare.Delete, 65536, FileOptions.Asynchronous | FileOptions.SequentialScan);
            if (cursor > stream.Length)
                return JsonSerializer.Serialize(new { cursor = stream.Length, truncated = false, source = path, error = "cursor is past the current session log length" });
            stream.Position = cursor;
            using var bytes = new MemoryStream();
            var lineCount = 0;
            while (stream.Position < stream.Length && lineCount < lineLimit && bytes.Length < 65536)
            {
                var value = stream.ReadByte();
                if (value < 0)
                    break;
                bytes.WriteByte((byte)value);
                if (value == '\n') lineCount++;
            }
            var nextCursor = stream.Position;
            return JsonSerializer.Serialize(new
            {
                cursor = nextCursor,
                truncated = nextCursor < stream.Length,
                source = path,
                completeLogBytes = stream.Length,
                text = Encoding.UTF8.GetString(bytes.ToArray())
            });
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            return JsonSerializer.Serialize(new { cursor, truncated = false, source = path, error = ex.Message });
        }
    }

    private static JsonElement? ReadJsonArtifact(string path)
    {
        try
        {
            using var document = JsonDocument.Parse(File.ReadAllText(path));
            return document.RootElement.Clone();
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException)
        {
            return null;
        }
    }

    public static void RecordStatus(int processId, string statusJson)
    {
        try
        {
            using var document = JsonDocument.Parse(statusJson);
            var root = document.RootElement;
            if (!root.TryGetProperty("online", out var online) || !online.GetBoolean() ||
                !root.TryGetProperty("processId", out var pid) || pid.GetInt32() != processId)
                return;
            var session = Sessions.Values.FirstOrDefault(candidate => candidate.Process.Id == processId);
            if (session is not null)
                session.LastKnownStatus = root.GetRawText();
        }
        catch (JsonException) { }
    }

    private static void RefreshExitState(OwnedSession session)
    {
        if (session.Process.HasExited && session.ExitedAtUtc is null)
            RecordProcessExit(session);
    }

    private static void RecordProcessExit(OwnedSession session)
    {
        try
        {
            if (!session.Process.HasExited)
                return;
            session.ExitCode = session.Process.ExitCode;
            session.ExitedAtUtc ??= DateTimeOffset.UtcNow;
            var reportPath = Path.Combine(session.SessionDirectory, "exit_report.json");
            var report = JsonSerializer.Serialize(new
            {
                sessionId = session.Id,
                processId = session.Process.Id,
                executablePath = session.ExecutablePath,
                processStartTimeUtc = session.StartTimeUtc,
                exitedAtUtc = session.ExitedAtUtc,
                exitCode = session.ExitCode,
                shutdownRequestedByMcp = session.ShutdownRequested,
                exitClassification = session.ShutdownRequested ? "mcp_requested_shutdown" : session.ExitCode == 0 ? "unrequested_exit_zero_status" : "abnormal_nonzero_exit",
                initialMap = session.Map,
                lastKnownStatus = session.LastKnownStatus,
                runtimeLogPath = Path.Combine(session.SessionDirectory, "home", "unified_runtime.log"),
                crashArtifactDirectory = Path.Combine(session.SessionDirectory, "logs"),
                minidumpCollectionConfigured = true
            });
            WriteDurableTextFile(reportPath, report);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidOperationException or Win32Exception)
        {
            // Keep the MCP helper alive if an exit report cannot be persisted.
        }
    }

    private static void WriteDurableTextFile(string path, string contents)
    {
        var bytes = Encoding.UTF8.GetBytes(contents);
        using var stream = new FileStream(path, FileMode.Create, FileAccess.Write, FileShare.Read,
            4096, FileOptions.WriteThrough);
        stream.Write(bytes, 0, bytes.Length);
        stream.Flush(flushToDisk: true);
    }

    private static void PersistSessionManifest(OwnedSession session)
    {
        var manifestPath = Path.Combine(session.SessionDirectory, "session_manifest.json");
        var manifest = JsonSerializer.Serialize(new
        {
            sessionId = session.Id,
            processId = session.Process.Id,
            executablePath = session.ExecutablePath,
            processStartTimeUtc = session.StartTimeUtc,
            runtimeDll = session.RuntimeDll,
            runtimeSha256 = session.RuntimeSha256,
            initialMap = session.Map,
            sessionToken = session.Token,
            backgroundAutomation = session.BackgroundAutomation,
            localDevelopmentSession = session.LocalDevelopmentSession,
            mcpOwned = true
        });
        File.WriteAllText(manifestPath, manifest);
    }

    private static PersistedSession ToPersistedSession(OwnedSession session)
    {
        var exited = true;
        try { exited = session.Process.HasExited; }
        catch (InvalidOperationException) { }
        return new PersistedSession(session.Id, session.Process.Id, session.ExecutablePath, session.StartTimeUtc,
            session.SessionDirectory, session.RuntimeDll, session.RuntimeSha256, session.Map, session.Token,
            session.BackgroundAutomation, session.LocalDevelopmentSession, exited, session.ExitCode, session.ExitedAtUtc, session.ShutdownRequested,
            session.LastKnownStatus);
    }

    private static bool TryReadPersistedSession(string sessionId, out PersistedSession? persisted)
    {
        persisted = null;
        if (!Guid.TryParse(sessionId, out _))
            return false;
        var sessionDirectory = Path.GetFullPath(Path.Combine(SessionRoot, sessionId));
        var sessionRoot = Path.GetFullPath(SessionRoot).TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar;
        if (!sessionDirectory.StartsWith(sessionRoot, StringComparison.OrdinalIgnoreCase) ||
            !string.Equals(Path.GetFileName(sessionDirectory), sessionId, StringComparison.OrdinalIgnoreCase))
            return false;
        var manifestPath = Path.Combine(sessionDirectory, "session_manifest.json");
        if (!File.Exists(manifestPath))
            return false;

        try
        {
            using var document = JsonDocument.Parse(File.ReadAllText(manifestPath));
            var root = document.RootElement;
            if (!root.TryGetProperty("mcpOwned", out var owned) || !owned.GetBoolean() ||
                !string.Equals(root.GetProperty("sessionId").GetString(), sessionId, StringComparison.OrdinalIgnoreCase))
                return false;
            var processId = root.GetProperty("processId").GetInt32();
            var executablePath = Path.GetFullPath(root.GetProperty("executablePath").GetString()!);
            var buildRoot = Path.GetFullPath(BuildRoot).TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar;
            if (!executablePath.StartsWith(buildRoot, StringComparison.OrdinalIgnoreCase) ||
                !string.Equals(Path.GetFileName(executablePath), "KisakCOD-Unified.exe", StringComparison.OrdinalIgnoreCase))
                return false;
            var startTimeUtc = root.GetProperty("processStartTimeUtc").GetDateTime().ToUniversalTime();
            var runtimeDll = root.TryGetProperty("runtimeDll", out var runtime) ? runtime.GetString() ?? "KisakCOD-MpRuntime.dll" : "KisakCOD-MpRuntime.dll";
            var runtimeSha256 = root.TryGetProperty("runtimeSha256", out var hash) ? hash.GetString() ?? "" : "";
            var map = root.TryGetProperty("initialMap", out var initialMap) ? initialMap.GetString() ?? "" : "";
            var token = root.TryGetProperty("sessionToken", out var tokenValue) ? tokenValue.GetString() ?? sessionId : sessionId;
            var background = root.TryGetProperty("backgroundAutomation", out var bg) && bg.GetBoolean();
            var localDevelopment = root.TryGetProperty("localDevelopmentSession", out var localDev) && localDev.GetBoolean();

            var sameProcessRunning = false;
            int? observedExitCode = null;
            using (var process = TryGetProcess(processId))
            {
                if (process is not null)
                {
                    try
                    {
                        var sameIdentity = process.StartTime.ToUniversalTime() == startTimeUtc &&
                            string.Equals(Path.GetFullPath(process.MainModule?.FileName ?? ""), executablePath, StringComparison.OrdinalIgnoreCase);
                        if (sameIdentity)
                        {
                            sameProcessRunning = !process.HasExited;
                            if (!sameProcessRunning)
                                observedExitCode = process.ExitCode;
                        }
                    }
                    catch (Exception ex) when (ex is InvalidOperationException or Win32Exception or NotSupportedException or ArgumentException)
                    {
                        // The process is not live with a verifiable identity.
                    }
                }
            }

            DateTimeOffset? exitedAtUtc = null;
            bool shutdownRequested = false;
            string? lastKnownStatus = null;
            var exitCode = observedExitCode;
            var exitReportPath = Path.Combine(sessionDirectory, "exit_report.json");
            if (File.Exists(exitReportPath))
            {
                try
                {
                    using var exitDocument = JsonDocument.Parse(File.ReadAllText(exitReportPath));
                    var exitRoot = exitDocument.RootElement;
                    if (exitRoot.TryGetProperty("exitCode", out var exitCodeValue) && exitCodeValue.ValueKind == JsonValueKind.Number)
                        exitCode = exitCodeValue.GetInt32();
                    if (exitRoot.TryGetProperty("exitedAtUtc", out var exitedValue) && exitedValue.ValueKind == JsonValueKind.String)
                        exitedAtUtc = exitedValue.GetDateTimeOffset();
                    shutdownRequested = exitRoot.TryGetProperty("shutdownRequestedByMcp", out var shutdownValue) && shutdownValue.GetBoolean();
                    if (exitRoot.TryGetProperty("lastKnownStatus", out var statusValue) && statusValue.ValueKind == JsonValueKind.String)
                        lastKnownStatus = statusValue.GetString();
                }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException or InvalidOperationException or FormatException)
                {
                    // A partial exit report does not invalidate the durable session manifest.
                }
            }

            persisted = new PersistedSession(sessionId, processId, executablePath, startTimeUtc, sessionDirectory,
                runtimeDll, runtimeSha256, map, token, background, localDevelopment, !sameProcessRunning, exitCode, exitedAtUtc,
                shutdownRequested, lastKnownStatus);
            return true;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException or InvalidOperationException or Win32Exception or ArgumentException or KeyNotFoundException or FormatException)
        {
            return false;
        }
    }

    private static Process? TryGetProcess(int processId)
    {
        try { return Process.GetProcessById(processId); }
        catch (ArgumentException) { return null; }
    }

    private static void RecoverOwnedSessions()
    {
        try
        {
            if (!Directory.Exists(SessionRoot))
                return;
            foreach (var manifestPath in Directory.EnumerateFiles(SessionRoot, "session_manifest.json", SearchOption.AllDirectories))
            {
                try
                {
                    var sessionId = Path.GetFileName(Path.GetDirectoryName(manifestPath))!;
                    if (!TryReadPersistedSession(sessionId, out var persisted) || persisted is null)
                        continue;
                    PersistedSessions[sessionId] = persisted;
                    if (persisted.ProcessExited)
                        continue;

                    var process = Process.GetProcessById(persisted.ProcessId);
                    var record = new OwnedSession(persisted.Id, persisted.Token, process, persisted.ExecutablePath,
                        persisted.StartTimeUtc, persisted.SessionDirectory, persisted.RuntimeDll, persisted.RuntimeSha256,
                        persisted.Map, persisted.BackgroundAutomation, persisted.LocalDevelopmentSession)
                    {
                        ExitCode = persisted.ExitCode,
                        ExitedAtUtc = persisted.ExitedAtUtc,
                        ShutdownRequested = persisted.ShutdownRequested,
                        LastKnownStatus = persisted.LastKnownStatus
                    };
                    if (!Sessions.TryAdd(sessionId!, record))
                    {
                        process.Dispose();
                        continue;
                    }
                    process.Exited += (_, _) => RecordProcessExit(record);
                    process.EnableRaisingEvents = true;
                }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException or InvalidOperationException or Win32Exception or ArgumentException or KeyNotFoundException or FormatException)
                {
                    // Ignore stale or malformed manifests; ownership requires a validated session manifest.
                }
            }
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            // Keep the MCP worker available if historical session metadata cannot be scanned.
        }
    }

    public static bool TryGetOwnedSessionDirectory(int processId, out string sessionId, out string sessionDirectory)
    {
        var session = Sessions.Values.FirstOrDefault(candidate => candidate.Process.Id == processId && !candidate.Process.HasExited);
        if (session is null)
        {
            sessionId = string.Empty;
            sessionDirectory = string.Empty;
            return false;
        }
        sessionId = session.Id;
        sessionDirectory = session.SessionDirectory;
        return true;
    }

    public static bool IsOwnedLocalDevelopmentProcess(int processId)
        => Sessions.Values.Any(candidate => candidate.Process.Id == processId && !candidate.Process.HasExited
            && candidate.LocalDevelopmentSession && VerifyIdentity(candidate));

    private static bool VerifyIdentity(OwnedSession session)
    {
        try
        {
            return !session.Process.HasExited && session.Process.StartTime.ToUniversalTime() == session.StartTimeUtc &&
                string.Equals(Path.GetFullPath(session.Process.MainModule?.FileName ?? ""), session.ExecutablePath, StringComparison.OrdinalIgnoreCase);
        }
        catch (Exception ex) when (ex is InvalidOperationException or Win32Exception or NotSupportedException or ArgumentException)
        {
            return false;
        }
    }

    private sealed record PersistedSession(string Id, int ProcessId, string ExecutablePath, DateTime StartTimeUtc,
        string SessionDirectory, string RuntimeDll, string RuntimeSha256, string Map, string Token,
        bool BackgroundAutomation, bool LocalDevelopmentSession, bool ProcessExited, int? ExitCode, DateTimeOffset? ExitedAtUtc,
        bool ShutdownRequested, string? LastKnownStatus);

    private sealed record OwnedSession(string Id, string Token, Process Process, string ExecutablePath,
        DateTime StartTimeUtc, string SessionDirectory, string RuntimeDll, string RuntimeSha256, string Map,
        bool BackgroundAutomation, bool LocalDevelopmentSession)
    {
        public string? LastKnownStatus { get; set; }
        public DateTimeOffset? ExitedAtUtc { get; set; }
        public int? ExitCode { get; set; }
        public bool ShutdownRequested { get; set; }
    }
}

internal static class DesktopIsolation
{
    private const int GwExStyle = -20;
    private const uint WsExNoActivate = 0x08000000;
    private const int SmXVirtualScreen = 76;
    private const int SmYVirtualScreen = 77;
    private const int SmCxVirtualScreen = 78;
    private const int SmCyVirtualScreen = 79;

    [StructLayout(LayoutKind.Sequential)] private struct Point { public int X; public int Y; }
    [StructLayout(LayoutKind.Sequential)] private struct Rect { public int Left; public int Top; public int Right; public int Bottom; }

    [DllImport("user32.dll")] private static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll", SetLastError = true)] private static extern uint GetWindowThreadProcessId(IntPtr window, out uint processId);
    [DllImport("user32.dll")] private static extern bool GetCursorPos(out Point point);
    [DllImport("user32.dll")] private static extern bool GetClipCursor(out Rect rect);
    [DllImport("user32.dll")] private static extern bool IsWindowVisible(IntPtr window);
    [DllImport("user32.dll")] private static extern bool IsIconic(IntPtr window);
    [DllImport("user32.dll", EntryPoint = "GetWindowLongPtrW", SetLastError = true)] private static extern IntPtr GetWindowLongPtr(IntPtr window, int index);
    [DllImport("user32.dll")] private static extern int GetSystemMetrics(int index);

    internal sealed record Snapshot(long ForegroundWindow, uint ForegroundProcessId, int CursorX, int CursorY,
        string ClipRect, bool? CursorClipped, bool? GameIsForeground, bool? WindowVisible,
        bool? WindowMinimized, bool? GameHasNoActivateStyle);

    public static string ReadStatus(int? processId)
    {
        try
        {
            var targets = GameBridge.GetLiveGameProcesses()
                .Where(p => processId is null || p.Id == processId.Value)
                .Select(p =>
                {
                    try { return (p.Id, p.MainModule?.FileName); }
                    catch (Exception ex) when (ex is InvalidOperationException or Win32Exception or NotSupportedException) { return (p.Id, (string?)null); }
                })
                .Where(p => !string.IsNullOrWhiteSpace(p.Item2))
                .ToArray();
            if (targets.Length != 1)
                return JsonSerializer.Serialize(new { available = false, error = targets.Length == 0 ? "No matching game process." : "Specify process_id when multiple games are running." });
            return JsonSerializer.Serialize(new { available = true, processId = targets[0].Id, executablePath = targets[0].Item2, desktop = Capture(targets[0].Id) });
        }
        catch (Exception ex) when (ex is Win32Exception or InvalidOperationException or NotSupportedException or ArgumentException)
        {
            return JsonSerializer.Serialize(new { available = false, error = ex.Message, errorType = ex.GetType().Name });
        }
    }

    public static Snapshot Capture(int? gameProcessId = null)
    {
        var foreground = GetForegroundWindow();
        _ = GetWindowThreadProcessId(foreground, out var foregroundProcessId);
        var pointOk = GetCursorPos(out var point);
        var clipOk = GetClipCursor(out var clip);
        var virtualLeft = GetSystemMetrics(SmXVirtualScreen);
        var virtualTop = GetSystemMetrics(SmYVirtualScreen);
        var virtualRight = virtualLeft + GetSystemMetrics(SmCxVirtualScreen);
        var virtualBottom = virtualTop + GetSystemMetrics(SmCyVirtualScreen);
        var window = IntPtr.Zero;
        var processFound = false;
        if (gameProcessId is not null)
        {
            try { using var process = Process.GetProcessById(gameProcessId.Value); window = process.MainWindowHandle; processFound = true; }
            catch (Exception ex) when (ex is ArgumentException or InvalidOperationException or Win32Exception) { }
        }
        var exStyle = window != IntPtr.Zero ? unchecked((uint)GetWindowLongPtr(window, GwExStyle).ToInt64()) : 0u;
        return new Snapshot(
            foreground.ToInt64(),
            foregroundProcessId,
            pointOk ? point.X : int.MinValue,
            pointOk ? point.Y : int.MinValue,
            clipOk ? $"{clip.Left},{clip.Top},{clip.Right},{clip.Bottom}" : "unavailable",
            clipOk ? clip.Left != virtualLeft || clip.Top != virtualTop || clip.Right != virtualRight || clip.Bottom != virtualBottom : null,
            processFound && window != IntPtr.Zero ? foreground == window : null,
            window != IntPtr.Zero ? IsWindowVisible(window) : null,
            window != IntPtr.Zero ? IsIconic(window) : null,
            window != IntPtr.Zero ? (exStyle & WsExNoActivate) != 0 : null);
    }
}

internal sealed record CapturedFrame(long ImageId, int ProcessId, ulong EngineCaptureId, int Width, int Height,
    byte[] Bgra, string MapName, uint FrameNumber, string RenderStage, DateTimeOffset CapturedAtUtc,
    string? ArtifactPath, string? SessionId);

internal static class CaptureStore
{
    private const int MaxFrames = 12;
    private const long MaxBytes = 96L * 1024 * 1024;
    private static readonly object Gate = new();
    private static readonly ConcurrentDictionary<long, CapturedFrame> Frames = new();
    private static readonly Queue<long> Order = new();
    private static long currentBytes;
    private static long nextImageId;

    public static long NextId() => Interlocked.Increment(ref nextImageId);

    public static void Add(CapturedFrame frame)
    {
        lock (Gate)
        {
            Frames[frame.ImageId] = frame;
            Order.Enqueue(frame.ImageId);
            currentBytes += frame.Bgra.LongLength;
            while (Order.Count > MaxFrames || currentBytes > MaxBytes)
            {
                var oldestId = Order.Dequeue();
                if (Frames.TryRemove(oldestId, out var removed))
                    currentBytes -= removed.Bgra.LongLength;
            }
        }
    }

    public static bool TryGet(long imageId, out CapturedFrame frame) => Frames.TryGetValue(imageId, out frame!);
}

internal static class GameImageAnalysis
{
    public static byte[] Crop(byte[] source, int sourceWidth, int sourceHeight, int x, int y, int width, int height)
    {
        if (x < 0 || y < 0 || width <= 0 || height <= 0 || (long)x + width > sourceWidth || (long)y + height > sourceHeight)
            throw new ArgumentOutOfRangeException(nameof(x), "Crop rectangle is outside the source image.");
        var result = new byte[checked(width * height * 4)];
        var sourceStride = checked(sourceWidth * 4);
        var rowBytes = checked(width * 4);
        for (var row = 0; row < height; row++)
            Buffer.BlockCopy(source, checked((y + row) * sourceStride + x * 4), result, row * rowBytes, rowBytes);
        return result;
    }

    public static CallToolResult Compare(long beforeImageId, long afterImageId, int? x, int? y, int? width, int? height, int amplification)
    {
        if (amplification is < 1 or > 16)
            return TextError("amplification must be between 1 and 16.");
        if (!CaptureStore.TryGet(beforeImageId, out var before))
            return TextError($"Image ID {beforeImageId} is not in the bounded capture cache.");
        if (!CaptureStore.TryGet(afterImageId, out var after))
            return TextError($"Image ID {afterImageId} is not in the bounded capture cache.");
        var cropRequested = x is not null || y is not null || width is not null || height is not null;
        if (cropRequested && (x is null || y is null || width is null || height is null || width <= 0 || height <= 0))
            return TextError("Provide a complete shared crop rectangle with positive width and height.");
        if (!cropRequested && (before.Width != after.Width || before.Height != after.Height))
            return TextError(JsonSerializer.Serialize(new { error = "Image dimensions differ; provide a shared crop rectangle inside both images.", beforeDimensions = new { width = before.Width, height = before.Height }, afterDimensions = new { width = after.Width, height = after.Height } }));

        var cropX = x ?? 0;
        var cropY = y ?? 0;
        var cropWidth = width ?? before.Width;
        var cropHeight = height ?? before.Height;
        try
        {
            var beforePixels = Crop(before.Bgra, before.Width, before.Height, cropX, cropY, cropWidth, cropHeight);
            var afterPixels = Crop(after.Bgra, after.Width, after.Height, cropX, cropY, cropWidth, cropHeight);
            var sideBySide = BuildSideBySide(beforePixels, afterPixels, cropWidth, cropHeight);
            var difference = new byte[checked(cropWidth * cropHeight * 4)];
            var amplified = new byte[difference.Length];
            long totalDelta = 0;
            double totalSquaredDelta = 0;
            var maxDelta = 0;
            var changedPixels = 0;
            for (var pixel = 0; pixel < cropWidth * cropHeight; pixel++)
            {
                var offset = pixel * 4;
                var pixelMax = 0;
                for (var channel = 0; channel < 3; channel++)
                {
                    var delta = Math.Abs(beforePixels[offset + channel] - afterPixels[offset + channel]);
                    difference[offset + channel] = (byte)delta;
                    amplified[offset + channel] = (byte)Math.Min(255, delta * amplification);
                    totalDelta += delta;
                    totalSquaredDelta += delta * delta;
                    pixelMax = Math.Max(pixelMax, delta);
                    maxDelta = Math.Max(maxDelta, delta);
                }
                difference[offset + 3] = 255;
                amplified[offset + 3] = 255;
                if (pixelMax > 5)
                    changedPixels++;
            }

            var componentCount = checked((long)cropWidth * cropHeight * 3);
            var imageBytes = new Dictionary<string, byte[]>
            {
                ["sideBySide"] = GameBridge.EncodePng(sideBySide, checked(cropWidth * 2), cropHeight),
                ["absoluteDifference"] = GameBridge.EncodePng(difference, cropWidth, cropHeight),
                ["amplifiedDifference"] = GameBridge.EncodePng(amplified, cropWidth, cropHeight)
            };
            var comparisonId = Guid.NewGuid().ToString("N");
            var artifactPaths = SaveComparisonArtifacts(before, comparisonId, imageBytes);
            var warnings = new List<string>();
            if (before.Width != after.Width || before.Height != after.Height)
                warnings.Add("Source dimensions differ; the same in-bounds crop was compared.");
            if (before.ProcessId != after.ProcessId)
                warnings.Add("Sources came from different processes; camera, projection, renderer settings, and content may differ.");
            if (before.MapName != after.MapName)
                warnings.Add("Sources came from different maps.");
            if (before.FrameNumber == after.FrameNumber)
                warnings.Add("Sources report the same engine frame; confirm they are distinct captures if a before/after change was expected.");
            warnings.Add("Pixel differences can include camera motion, animation, particle variation, and exposure; a high score alone does not prove a renderer regression.");
            var metadata = JsonSerializer.Serialize(new
            {
                comparisonId,
                sources = new[]
                {
                    new { imageId = before.ImageId, before.ProcessId, before.MapName, before.FrameNumber, before.CapturedAtUtc, before.RenderStage, before.Width, before.Height },
                    new { imageId = after.ImageId, after.ProcessId, after.MapName, after.FrameNumber, after.CapturedAtUtc, after.RenderStage, after.Width, after.Height }
                },
                crop = new { x = cropX, y = cropY, width = cropWidth, height = cropHeight },
                metrics = new
                {
                    definition = "MAE and RMSE are computed over the B, G, and R byte channels in [0,255]; changedPixels counts pixels whose maximum channel delta exceeds 5.",
                    meanAbsoluteChannelDifference = (double)totalDelta / componentCount,
                    rootMeanSquareChannelDifference = Math.Sqrt(totalSquaredDelta / componentCount),
                    maximumChannelDifference = maxDelta,
                    changedPixelsAbove5 = changedPixels,
                    totalPixels = checked(cropWidth * cropHeight),
                    amplification,
                    amplificationDefinition = "Each absolute difference channel is multiplied by amplification and clamped to [0,255]."
                },
                warnings,
                artifactPaths
            });
            return new CallToolResult
            {
                Content = new List<ContentBlock>
                {
                    ImageContentBlock.FromBytes(imageBytes["sideBySide"], "image/png"),
                    ImageContentBlock.FromBytes(imageBytes["absoluteDifference"], "image/png"),
                    ImageContentBlock.FromBytes(imageBytes["amplifiedDifference"], "image/png"),
                    new TextContentBlock { Text = metadata }
                }
            };
        }
        catch (Exception ex) when (ex is ArgumentOutOfRangeException or OverflowException or IOException or UnauthorizedAccessException)
        {
            return TextError(ex.Message);
        }
    }

    private static byte[] BuildSideBySide(byte[] left, byte[] right, int width, int height)
    {
        var combined = new byte[checked(width * 2 * height * 4)];
        var rowBytes = checked(width * 4);
        var combinedStride = rowBytes * 2;
        for (var row = 0; row < height; row++)
        {
            Buffer.BlockCopy(left, row * rowBytes, combined, row * combinedStride, rowBytes);
            Buffer.BlockCopy(right, row * rowBytes, combined, row * combinedStride + rowBytes, rowBytes);
        }
        return combined;
    }

    private static object? SaveComparisonArtifacts(CapturedFrame before, string comparisonId, IReadOnlyDictionary<string, byte[]> images)
    {
        if (before.SessionId is null || before.ArtifactPath is null)
            return null;
        var directory = Path.GetDirectoryName(before.ArtifactPath);
        if (directory is null)
            return null;
        Directory.CreateDirectory(directory);
        var paths = new Dictionary<string, string>();
        foreach (var image in images)
        {
            var path = Path.Combine(directory, $"comparison_{comparisonId}_{image.Key}.png");
            File.WriteAllBytes(path, image.Value);
            paths[image.Key] = path;
        }
        return paths;
    }

    private static CallToolResult TextError(string error) => new()
    {
        Content = new List<ContentBlock> { new TextContentBlock { Text = error } }
    };
}

internal static class GameRuntimeDiagnostics
{
    public static async Task<string> GpuStatusAsync(int? processId)
    {
        var statusText = await GameBridge.RequestAsync("status", processId);
        using var statusDoc = JsonDocument.Parse(statusText);
        var status = statusDoc.RootElement;
        if (status.TryGetProperty("online", out var online) && !online.GetBoolean())
            return JsonSerializer.Serialize(new { available = false, session = status.Clone() });
        var d3dDeviceAvailable = status.TryGetProperty("d3dDeviceAvailable", out var device) && device.GetBoolean();
        return JsonSerializer.Serialize(new
        {
            available = true,
            processId = status.TryGetProperty("processId", out var pid) ? pid.GetInt32() : (int?)null,
            mapName = status.TryGetProperty("mapName", out var map) ? map.GetString() : null,
            frameNumber = status.TryGetProperty("frameNumber", out var frame) ? frame.GetUInt32() : 0,
            d3d9DeviceAvailable = d3dDeviceAvailable,
            d3dDeviceType = status.TryGetProperty("d3dDeviceType", out var type) ? type.GetUInt32() : 0,
            deviceTypeName = status.TryGetProperty("d3dDeviceType", out var typeName) ? typeName.GetUInt32() switch { 1 => "HAL", 2 => "REF", 3 => "SW", 4 => "NULLREF", _ => "unavailable" } : "unavailable",
            gpuRenderingAvailable = d3dDeviceAvailable && status.TryGetProperty("d3dDeviceType", out var gpuType) && gpuType.GetUInt32() == 1,
            gpuRenderingEvidence = d3dDeviceAvailable ? "The runtime reports an initialized D3D9 device and device type; the backbuffer capture is the visual output check." : "No initialized D3D9 device is currently reported.",
            gpuTimeAvailable = false,
            gpuTimeUnavailableReason = "This runtime build does not currently collect D3D9 timestamp/disjoint queries."
        });
    }

    public static async Task<string> DiagnosticsAsync(int? processId)
    {
        var statusText = await GameBridge.RequestAsync("status", processId);
        using var statusDoc = JsonDocument.Parse(statusText);
        var status = statusDoc.RootElement.Clone();
        if (status.TryGetProperty("online", out var online) && !online.GetBoolean())
            return JsonSerializer.Serialize(new { available = false, session = status });

        var logsText = await GameBridge.RequestAsync("logs\t0\t200", processId);
        using var logsDoc = JsonDocument.Parse(logsText);
        var logsRoot = logsDoc.RootElement;
        var logText = logsRoot.TryGetProperty("text", out var text) ? text.GetString() ?? string.Empty : string.Empty;
        var lines = logText.Split('\n', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
        var engineErrors = lines.Where(line => line.Contains("ERROR:", StringComparison.OrdinalIgnoreCase) ||
            line.Contains("fatal error", StringComparison.OrdinalIgnoreCase) ||
            line.Contains("Com_Error", StringComparison.OrdinalIgnoreCase)).TakeLast(20).ToArray();
        var scriptErrors = lines.Where(line => line.Contains("script runtime error", StringComparison.OrdinalIgnoreCase) ||
            line.Contains("script exception", StringComparison.OrdinalIgnoreCase) ||
            line.Contains("unresolved function", StringComparison.OrdinalIgnoreCase) ||
            line.Contains("unresolved method", StringComparison.OrdinalIgnoreCase)).TakeLast(40).ToArray();
        return JsonSerializer.Serialize(new
        {
            available = true,
            session = status,
            logCursor = logsRoot.TryGetProperty("cursor", out var cursor) ? cursor.GetInt64() : 0,
            logsTruncated = logsRoot.TryGetProperty("truncated", out var truncated) && truncated.GetBoolean(),
            lastEngineError = engineErrors.LastOrDefault(),
            recentEngineErrors = engineErrors,
            recentScriptErrors = scriptErrors,
            unavailableMetrics = new[]
            {
                "per-player team, spawn, position, and weapon state",
                "actor allocation and active actor counts",
                "active Zombies round and script exception structure",
                "map-load phase transitions",
                "server simulation tick time",
                "GPU time, present time, and draw-call timing"
            }
        });
    }

    public static async Task<string> PerformanceAsync(int sampleSeconds, int? processId)
    {
        if (sampleSeconds is < 1 or > 30)
            return "{\"error\":\"sample_seconds must be between 1 and 30\"}";
        var initialText = await GameBridge.RequestAsync("status", processId);
        using var initialDoc = JsonDocument.Parse(initialText);
        var initial = initialDoc.RootElement;
        if (!initial.TryGetProperty("online", out var online) || !online.GetBoolean() || !initial.TryGetProperty("processId", out var pidValue))
            return JsonSerializer.Serialize(new { sampled = false, session = initial.Clone() });
        var targetPid = pidValue.GetInt32();
        using var process = Process.GetProcessById(targetPid);
        var cpuStartMs = process.TotalProcessorTime.TotalMilliseconds;
        var initialFrame = initial.TryGetProperty("frameNumber", out var initialFrameValue) ? initialFrameValue.GetUInt32() : 0;
        var lastFrame = initialFrame;
        var lastFrameSampleMs = 0.0;
        var frameIntervalsMs = new List<double>();
        var totalFrames = 0UL;
        var sampleWindow = Stopwatch.StartNew();
        var disconnected = false;
        var statusPollCount = 0;
        do
        {
            await Task.Delay(200);
            var currentText = await GameBridge.RequestAsync("status", targetPid);
            statusPollCount++;
            using var currentDoc = JsonDocument.Parse(currentText);
            var current = currentDoc.RootElement;
            if (!current.TryGetProperty("online", out var currentOnline) || !currentOnline.GetBoolean())
            {
                disconnected = true;
                break;
            }
            var currentFrame = current.TryGetProperty("frameNumber", out var frameValue) ? frameValue.GetUInt32() : lastFrame;
            if (currentFrame > lastFrame)
            {
                var elapsedMs = sampleWindow.Elapsed.TotalMilliseconds;
                var frameDelta = currentFrame - lastFrame;
                frameIntervalsMs.Add((elapsedMs - lastFrameSampleMs) / frameDelta);
                totalFrames += frameDelta;
                lastFrame = currentFrame;
                lastFrameSampleMs = elapsedMs;
            }
        } while (sampleWindow.Elapsed < TimeSpan.FromSeconds(sampleSeconds));

        var actualSeconds = sampleWindow.Elapsed.TotalSeconds;
        var cpuEndMs = 0.0;
        long workingSetBytes = 0;
        if (!process.HasExited)
        {
            cpuEndMs = process.TotalProcessorTime.TotalMilliseconds;
            workingSetBytes = process.WorkingSet64;
        }
        var sorted = frameIntervalsMs.OrderBy(value => value).ToArray();
        double? Mean() => sorted.Length == 0 ? null : sorted.Average();
        double? Median() => sorted.Length == 0 ? null : Percentile(sorted, 0.50);
        double? P95() => sorted.Length == 0 ? null : Percentile(sorted, 0.95);
        double? Maximum() => sorted.Length == 0 ? null : sorted[^1];
        var cpuMilliseconds = Math.Max(0, cpuEndMs - cpuStartMs);
        var cpuPercentOfOneLogicalProcessor = actualSeconds > 0 ? 100.0 * cpuMilliseconds / (actualSeconds * 1000.0) : (double?)null;
        return JsonSerializer.Serialize(new
        {
            sampled = !disconnected,
            processId = targetPid,
            sampleWindowSecondsRequested = sampleSeconds,
            sampleWindowSecondsActual = actualSeconds,
            statusPollCount,
            frameCounterSource = "unified_runtime_com_frameNumber",
            frameCountStart = initialFrame,
            frameCountEnd = lastFrame,
            frameCount = totalFrames,
            sampledFrameIntervalWindows = sorted.Length,
            estimatedFramesPerSecond = actualSeconds > 0 && totalFrames > 0 ? totalFrames / actualSeconds : (double?)null,
            sampledFrameIntervalMs = new { mean = Mean(), median = Median(), p95 = P95(), maximum = Maximum(), sampleCount = sorted.Length, method = "elapsed time between status polls divided by observed unified host frame-loop advance" },
            processCpuMilliseconds = disconnected ? (double?)null : cpuMilliseconds,
            processCpuPercentOfOneLogicalProcessor = disconnected ? (double?)null : cpuPercentOfOneLogicalProcessor,
            processCpuPercentOfMachineCapacity = disconnected || cpuPercentOfOneLogicalProcessor is null ? (double?)null : cpuPercentOfOneLogicalProcessor.Value / Environment.ProcessorCount,
            logicalProcessorCount = Environment.ProcessorCount,
            workingSetBytes = workingSetBytes > 0 ? workingSetBytes : (long?)null,
            serverTickTimeAvailable = false,
            gpuTimeAvailable = false,
            presentTimeAvailable = false,
            drawCallTimingAvailable = false
        });
    }

    private static double Percentile(double[] sorted, double percentile)
    {
        var index = Math.Clamp((int)Math.Ceiling(percentile * sorted.Length) - 1, 0, sorted.Length - 1);
        return sorted[index];
    }
}

internal static class GameControlCli
{
    private const string DefaultExe = @"C:\CODmashup\Build\JohnShootsgood\unified\native-x64-20261202\app-x64\Release\KisakCOD-Unified.exe";
    private const string DefaultCod4 = @"D:\SteamLibrary\steamapps\common\Call of Duty 4";
    private const string DefaultWaW = @"D:\SteamLibrary\steamapps\common\Call of Duty World at War";

    public static async Task<int> RunAsync(string[] args)
    {
        if (args.Length == 0 || args[0] is "help" or "--help" or "-h")
        {
            Console.WriteLine("Usage: dotnet JohnShootsgood.GameControl.Worker.dll --cli <discover|status|info|identity|launch|command|wait|logs|capture|input|position|crash|shutdown> [options]");
            Console.WriteLine("Use --help after a command for its options. Output is JSON; exit codes: 0 success, 2 usage, 3 unavailable/timeout, 4 rejected/failed operation.");
            return 0;
        }

        try
        {
            var operation = args[0].ToLowerInvariant();
            var options = Parse(args.Skip(1).ToArray());
            if (options.ContainsKey("help"))
            {
                Console.WriteLine(Help(operation));
                return 0;
            }
            string result = "{}";
            int exitCode = 0;
            switch (operation)
            {
                case "discover":
                    result = await GameBridge.DiscoverAsync();
                    break;
                case "status":
                    result = await GameControlTools.GameStatus(IntOption(options, "pid"));
                    exitCode = Online(result) ? 0 : 3;
                    break;
                case "info":
                    result = await GameControlTools.GameInfo(IntOption(options, "pid"));
                    exitCode = Online(result) ? 0 : 3;
                    break;
                case "identity":
                    result = Identity(IntOption(options, "pid"));
                    exitCode = Online(result) ? 0 : 3;
                    break;
                case "launch":
                {
                    var existing = JsonDocument.Parse(await GameBridge.DiscoverAsync()).RootElement.GetProperty("count").GetInt32();
                    if (existing != 0)
                    {
                        Write(new { launched = false, error = "A KisakCOD-Unified process is already running; refusing to create a competing test session. Use discover or shut down the owned session first." });
                        return 4;
                    }
                    var mode = Get(options, "mode", "foreground");
                    if (mode is not ("foreground" or "background")) throw new ArgumentException("--mode must be foreground or background.");
                    result = await GameProcessManager.LaunchAsync(
                        Get(options, "exe", DefaultExe), GetRequired(options, "map"), Get(options, "cod4-root", DefaultCod4),
                        Get(options, "waw-root", DefaultWaW), "KisakCOD-MpRuntime.dll", Get(options, "resolution", "1280x720"),
                        mode == "background", options.GetValueOrDefault("home"), localDevelopmentSession: true);
                    exitCode = BoolProperty(result, "launched") ? 0 : 4;
                    break;
                }
                case "command":
                {
                    var command = GetRequired(options, "command");
                    result = await ExecuteCommandAsync(command, IntOption(options, "pid"),
                        options.ContainsKey("wait"), IntOption(options, "timeout-ms") ?? 10000);
                    exitCode = options.ContainsKey("wait")
                        ? BoolProperty(result, "completed") ? 0 : 3
                        : BoolProperty(result, "accepted") ? 0 : 4;
                    break;
                }
                case "input":
                {
                    var action = GetRequired(options, "action");
                    var duration = GetRequired(options, "milliseconds");
                    result = await ExecuteCommandAsync($"jsg_input {action} {duration}", IntOption(options, "pid"), true,
                        IntOption(options, "timeout-ms") ?? 10000);
                    exitCode = BoolProperty(result, "completed") ? 0 : 4;
                    break;
                }
                case "position":
                {
                    var pid = IntOption(options, "pid");
                    if (pid is null || !GameProcessManager.IsOwnedLocalDevelopmentProcess(pid.Value))
                    {
                        Write(new { completed = false, error = "position requires an explicitly owned local development session; ordinary online processes are not eligible." });
                        return 4;
                    }
                    var x = GetRequired(options, "x"); var y = GetRequired(options, "y"); var z = GetRequired(options, "z");
                    var yaw = GetRequired(options, "yaw"); var pitch = GetRequired(options, "pitch");
                    var developer = await ExecuteCommandAsync("developer 1", pid, true, IntOption(options, "timeout-ms") ?? 10000);
                    if (!BoolProperty(developer, "completed")) { Console.WriteLine(developer); return 4; }
                    result = await ExecuteCommandAsync($"jsg_campaign_teleport {x} {y} {z} {yaw} {pitch}", pid, true,
                        IntOption(options, "timeout-ms") ?? 10000);
                    if (BoolProperty(result, "completed"))
                    {
                        var snapshot = await ExecuteCommandAsync("jsg_input state", pid, true, IntOption(options, "timeout-ms") ?? 10000);
                        using var logDoc = JsonDocument.Parse(await RecentLogsAsync(pid));
                        Write(new { completed = BoolProperty(result, "completed"), requested = new { x, y, z, yaw, pitch }, teleport = JsonDocument.Parse(result).RootElement.Clone(), clientSnapshotCommand = JsonDocument.Parse(snapshot).RootElement.Clone(), logs = logDoc.RootElement.Clone(), note = "Requested coordinates are the immediate TeleportPlayer target; later collision and physics may settle at a different position." });
                        return BoolProperty(snapshot, "completed") ? 0 : 4;
                    }
                    exitCode = 4;
                    break;
                }
                case "wait":
                {
                    var condition = GetRequired(options, "condition");
                    result = await GameControlTools.GameWaitFor(condition, options.GetValueOrDefault("value"), LongOption(options, "command-id"),
                        IntOption(options, "timeout-ms") ?? 30000, IntOption(options, "pid"));
                    exitCode = BoolProperty(result, "reached") ? 0 : 3;
                    break;
                }
                case "logs":
                    result = await GameControlTools.GameLogs(LongOption(options, "cursor") ?? 0,
                        IntOption(options, "lines") ?? 100, IntOption(options, "pid"));
                    exitCode = BoolProperty(result, "error") ? 4 : 0;
                    break;
                case "capture":
                {
                    var output = GetRequired(options, "out");
                    var captured = await GameBridge.CaptureAsync(IntOption(options, "pid"), outputPath: output);
                    var content = captured.Content ?? new List<ContentBlock>();
                    var metadata = content.OfType<TextContentBlock>()
                        .Select(block => block.Text)
                        .FirstOrDefault(text => HasCapturedDimensions(text))
                        ?? content.OfType<TextContentBlock>().FirstOrDefault()?.Text
                        ?? "{\"captureSucceeded\":false,\"error\":\"capture returned no metadata\"}";
                    Console.WriteLine(metadata);
                    exitCode = HasCapturedDimensions(metadata) && File.Exists(output)
                        && new FileInfo(output).Length >= 8 ? 0 : 3;
                    break;
                }
                case "crash":
                    result = await GameControlTools.GameCrashReport(GetRequired(options, "session"));
                    exitCode = BoolProperty(result, "available") ? 0 : 4;
                    break;
                case "shutdown":
                    result = await GameControlTools.GameShutdown(GetRequired(options, "session"));
                    exitCode = BoolProperty(result, "shutdown") ? 0 : 4;
                    break;
                default:
                    throw new ArgumentException($"Unknown operation '{operation}'. Run --cli --help for usage.");
            }
            Console.WriteLine(result);
            return exitCode;
        }
        catch (ArgumentException ex)
        {
            Write(new { error = ex.Message });
            return 2;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or TimeoutException or JsonException or InvalidOperationException)
        {
            Write(new { error = ex.Message, operationFailed = true });
            return 4;
        }
    }

    private static async Task<string> ExecuteCommandAsync(string command, int? pid, bool wait, int timeoutMs)
    {
        var acceptedText = await GameControlTools.GameCommand(command, pid);
        using var accepted = JsonDocument.Parse(acceptedText);
        if (!accepted.RootElement.TryGetProperty("accepted", out var acceptedValue) || !acceptedValue.GetBoolean())
            return JsonSerializer.Serialize(new { accepted = false, completed = false, operation = command, response = accepted.RootElement.Clone() });
        var commandId = accepted.RootElement.GetProperty("commandId").GetInt64();
        if (!wait)
            return JsonSerializer.Serialize(new { accepted = true, queued = true, completed = false, commandId, operation = command, response = accepted.RootElement.Clone() });
        var completedText = await GameControlTools.GameWaitFor("command_executed", command_id: commandId, timeout_ms: timeoutMs, process_id: pid);
        using var completed = JsonDocument.Parse(completedText);
        return JsonSerializer.Serialize(new { accepted = true, queued = true, completed = completed.RootElement.TryGetProperty("reached", out var reached) && reached.GetBoolean(), commandId, operation = command, completion = completed.RootElement.Clone() });
    }

    private static async Task<string> RecentLogsAsync(int? pid)
    {
        var first = JsonDocument.Parse(await GameControlTools.GameLogs(0, 1, pid));
        using (first)
        {
            if (!first.RootElement.TryGetProperty("completeLogBytes", out var byteCount) || byteCount.ValueKind != JsonValueKind.Number)
                return first.RootElement.GetRawText();
            var cursor = Math.Max(0, byteCount.GetInt64() - 8192);
            return await GameControlTools.GameLogs(cursor, 100, pid);
        }
    }

    private static string Identity(int? pid)
    {
        var processes = pid is null ? GameBridge.GetLiveGameProcesses() : new[] { Process.GetProcessById(pid.Value) };
        if (processes.Length != 1) return JsonSerializer.Serialize(new { online = false, error = processes.Length == 0 ? "No unified game process is running." : "Multiple game processes are running; specify --pid." });
        using var process = processes[0];
        try
        {
            var exe = Path.GetFullPath(process.MainModule?.FileName ?? "");
            if (!string.Equals(Path.GetFileName(exe), "KisakCOD-Unified.exe", StringComparison.OrdinalIgnoreCase))
                return JsonSerializer.Serialize(new { online = false, processId = process.Id, error = "Selected PID is not KisakCOD-Unified.exe." });
            var runtime = Path.Combine(Path.GetDirectoryName(exe)!, "KisakCOD-MpRuntime.dll");
            var hash = File.Exists(runtime) ? Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(runtime))) : null;
            var status = JsonDocument.Parse(GameBridge.RequestAsync("status", process.Id).GetAwaiter().GetResult()).RootElement.Clone();
            return JsonSerializer.Serialize(new { online = true, processId = process.Id, startTimeUtc = process.StartTime.ToUniversalTime(), executablePath = exe, executableSha256 = Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(exe))), activeRuntimePath = runtime, runtimeFileSha256 = hash, runtimeLoaded = process.Modules.Cast<ProcessModule>().Any(m => string.Equals(m.FileName, runtime, StringComparison.OrdinalIgnoreCase)), status });
        }
        catch (Exception ex) when (ex is InvalidOperationException or System.ComponentModel.Win32Exception or IOException or UnauthorizedAccessException)
        {
            return JsonSerializer.Serialize(new { online = false, processId = process.Id, error = ex.Message });
        }
    }

    private static Dictionary<string, string> Parse(string[] args)
    {
        var result = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        for (var i = 0; i < args.Length; i++)
        {
            if (!args[i].StartsWith("--", StringComparison.Ordinal)) throw new ArgumentException($"Unexpected argument '{args[i]}'.");
            var key = args[i][2..];
            if (key is "help" or "wait") { result[key] = "true"; continue; }
            if (i + 1 >= args.Length || args[i + 1].StartsWith("--", StringComparison.Ordinal)) throw new ArgumentException($"Option --{key} requires a value.");
            result[key] = args[++i];
        }
        return result;
    }

    private static string Get(Dictionary<string,string> o, string key, string fallback) => o.TryGetValue(key, out var value) ? value : fallback;
    private static string GetRequired(Dictionary<string,string> o, string key) => o.TryGetValue(key, out var value) && !string.IsNullOrWhiteSpace(value) ? value : throw new ArgumentException($"--{key} is required.");
    private static int? IntOption(Dictionary<string,string> o, string key) => o.TryGetValue(key, out var value) && int.TryParse(value, out var parsed) ? parsed : null;
    private static long? LongOption(Dictionary<string,string> o, string key) => o.TryGetValue(key, out var value) && long.TryParse(value, out var parsed) ? parsed : null;
    private static bool Online(string json) => BoolProperty(json, "online");
    private static bool BoolProperty(string json, string property)
    {
        try { using var d = JsonDocument.Parse(json); return d.RootElement.TryGetProperty(property, out var value) && value.ValueKind == JsonValueKind.True; }
        catch (JsonException) { return false; }
    }
    private static bool HasCapturedDimensions(string json)
    {
        try
        {
            using var document = JsonDocument.Parse(json);
            var root = document.RootElement;
            if (root.TryGetProperty("captureSucceeded", out var success) && success.ValueKind == JsonValueKind.False)
                return false;
            return root.TryGetProperty("width", out var width) && width.TryGetInt32(out var w) && w > 0
                && root.TryGetProperty("height", out var height) && height.TryGetInt32(out var h) && h > 0;
        }
        catch (JsonException) { return false; }
    }
    private static void Write(object value) => Console.WriteLine(JsonSerializer.Serialize(value));
    private static string Help(string op) => op switch
    {
        "launch" => "launch --map mp_makin [--mode foreground|background] [--exe PATH] [--resolution 1280x720] [--cod4-root PATH] [--waw-root PATH]",
        "command" => "command --command 'developer 1' [--pid PID] [--wait] [--timeout-ms 10000]",
        "wait" => "wait --condition client_active|server_running|map_name|frame_advanced|command_executed [--value VALUE] [--command-id ID] [--pid PID] [--timeout-ms 30000]",
        "capture" => "capture --out C:\\path\\capture.png [--pid PID]",
        "position" => "position --pid PID --x X --y Y --z Z --yaw YAW --pitch PITCH [--timeout-ms 10000] (explicitly owned local development session only)",
        "input" => "input --action forward|back|left|right|jump|sprint|crouch|prone|attack|reload|use|stop|state|view --milliseconds N [--pid PID]",
        "logs" => "logs [--cursor BYTES] [--lines 100] [--pid PID]",
        "shutdown" => "shutdown --session SESSION_ID",
        "crash" => "crash --session SESSION_ID",
        _ => $"{op} [--pid PID]"
    };
}
