using System.ComponentModel;
using System.Diagnostics;
using System.Text.Json;
using System.Text.Json.Nodes;

// This small executable owns Codex's stdio connection. The MCP implementation is
// launched from immutable version directories and can therefore be replaced while
// this process remains loaded by Codex.
var installRoot = AppContext.BaseDirectory;
var workerRoot = Path.GetFullPath(Path.Combine(installRoot, "worker-versions"));
var activeFile = Path.Combine(installRoot, "active-worker.json");
var loadedFile = Path.Combine(installRoot, "loaded-worker.json");
WorkerProcess? worker = null;
string? activeVersion = null;
JsonNode? initializeRequest = null;
var initializedNotification = false;
var reloadNumber = 0;

try
{
    while (await Console.In.ReadLineAsync() is { } line)
    {
        JsonNode? request;
        try { request = JsonNode.Parse(line); }
        catch (JsonException)
        {
            Console.Error.WriteLine("Game Control host received malformed JSON-RPC input.");
            continue;
        }

        var method = request?["method"]?.GetValue<string>();
        var hasId = request is JsonObject obj && obj.ContainsKey("id");
        var requestId = hasId ? request!["id"]?.ToJsonString() ?? "null" : null;

        try
        {
            var desired = ReadActiveWorker(workerRoot, activeFile);
            if (worker is null || !string.Equals(activeVersion, desired.Version, StringComparison.Ordinal))
            {
                await StopWorkerAsync(worker);
                TryDelete(loadedFile);
                worker = StartWorker(desired.DllPath);
                activeVersion = desired.Version;
                WriteLoadedVersion(loadedFile, activeVersion);

                if (initializeRequest is not null)
                {
                    var replay = (JsonObject)initializeRequest.DeepClone();
                    replay["id"] = $"game-control-host-reload-{++reloadNumber}";
                    await ForwardAsync(worker, replay.ToJsonString(), replay["id"]!.ToJsonString());
                    if (initializedNotification)
                        await ForwardAsync(worker, "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}", null);
                }
            }

            if (method == "initialize" && request is not null)
                initializeRequest = request.DeepClone();
            if (method == "notifications/initialized")
                initializedNotification = true;

            await ForwardAsync(worker, line, requestId);
        }
        catch (Exception ex) when (ex is IOException or InvalidOperationException or JsonException or Win32Exception or UnauthorizedAccessException or TimeoutException or OperationCanceledException)
        {
            var reason = ex is OperationCanceledException
                ? "Game Control worker exceeded the 150 second request limit."
                : ex.Message;
            Console.Error.WriteLine($"Game Control worker unavailable: {reason}");
            if (hasId)
                await Console.Out.WriteLineAsync(JsonSerializer.Serialize(new
                {
                    jsonrpc = "2.0",
                    id = request is JsonObject requestObject && requestObject.TryGetPropertyValue("id", out var idNode) ? idNode : null,
                    error = new { code = -32603, message = "Game Control worker could not handle this request. It will be restarted on the next request." }
                }));
            await Console.Out.FlushAsync();
            await StopWorkerAsync(worker);
            worker = null;
            activeVersion = null;
            TryDelete(loadedFile);
        }
    }
}
finally
{
    await StopWorkerAsync(worker);
    TryDelete(loadedFile);
}

static (string Version, string DllPath) ReadActiveWorker(string workerRoot, string activeFile)
{
    if (!File.Exists(activeFile))
        throw new FileNotFoundException("The Game Control worker has not been deployed yet.", activeFile);
    using var document = JsonDocument.Parse(File.ReadAllText(activeFile));
    var version = document.RootElement.GetProperty("version").GetString();
    if (string.IsNullOrWhiteSpace(version) || version.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0 || version.Contains("..", StringComparison.Ordinal))
        throw new InvalidDataException("The active worker version is invalid.");
    var versionDirectory = Path.GetFullPath(Path.Combine(workerRoot, version));
    if (!versionDirectory.StartsWith(Path.GetFullPath(workerRoot) + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase))
        throw new InvalidDataException("The active worker path escapes the worker version directory.");
    var dll = Path.Combine(versionDirectory, "JohnShootsgood.GameControl.Worker.dll");
    if (!File.Exists(dll))
        throw new FileNotFoundException("The active Game Control worker assembly is missing.", dll);
    return (version, dll);
}

static WorkerProcess StartWorker(string dllPath)
{
    var process = Process.Start(new ProcessStartInfo("dotnet")
    {
        ArgumentList = { dllPath },
        WorkingDirectory = Path.GetDirectoryName(dllPath)!,
        UseShellExecute = false,
        CreateNoWindow = true,
        RedirectStandardInput = true,
        RedirectStandardOutput = true,
        RedirectStandardError = true
    }) ?? throw new InvalidOperationException("Windows did not start the Game Control worker.");
    _ = Task.Run(async () =>
    {
        while (await process.StandardError.ReadLineAsync() is { } errorLine)
            Console.Error.WriteLine($"[Game Control worker] {errorLine}");
    });
    return new WorkerProcess(process);
}

static async Task ForwardAsync(WorkerProcess worker, string line, string? expectedId)
{
    if (worker.Process.HasExited)
        throw new InvalidOperationException($"Game Control worker exited with code {worker.Process.ExitCode}.");
    using var requestTimeout = new CancellationTokenSource(TimeSpan.FromSeconds(150));
    await worker.Process.StandardInput.WriteLineAsync(line.AsMemory(), requestTimeout.Token);
    await worker.Process.StandardInput.FlushAsync(requestTimeout.Token);
    if (expectedId is null)
        return;

    while (await worker.Process.StandardOutput.ReadLineAsync(requestTimeout.Token) is { } response)
    {
        JsonNode? parsed;
        try { parsed = JsonNode.Parse(response); }
        catch (JsonException)
        {
            await Console.Out.WriteLineAsync(response);
            await Console.Out.FlushAsync();
            continue;
        }
        if (parsed is JsonObject obj && obj.TryGetPropertyValue("id", out var id) && id?.ToJsonString() == expectedId)
        {
            await Console.Out.WriteLineAsync(response);
            await Console.Out.FlushAsync();
            return;
        }
        await Console.Out.WriteLineAsync(response);
        await Console.Out.FlushAsync();
    }
    if (requestTimeout.IsCancellationRequested)
        throw new TimeoutException("Game Control worker did not answer within 150 seconds; it will be restarted for the next request.");
    throw new InvalidOperationException("Game Control worker closed its protocol output before replying.");
}

static async Task StopWorkerAsync(WorkerProcess? worker)
{
    if (worker is null)
        return;
    try { worker.Process.StandardInput.Close(); }
    catch (Exception ex) when (ex is IOException or InvalidOperationException) { }
    try { await worker.Process.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(3)); }
    catch (TimeoutException)
    {
        try
        {
            if (!worker.Process.HasExited)
            {
                worker.Process.Kill(entireProcessTree: false);
                await worker.Process.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(3));
            }
        }
        catch (Exception ex) when (ex is InvalidOperationException or Win32Exception or TimeoutException) { }
    }
    finally { worker.Process.Dispose(); }
}

static void WriteLoadedVersion(string loadedFile, string version)
{
    var temporary = loadedFile + ".tmp";
    File.WriteAllText(temporary, JsonSerializer.Serialize(new { version, processId = Environment.ProcessId }));
    if (File.Exists(loadedFile)) File.Move(temporary, loadedFile, overwrite: true);
    else File.Move(temporary, loadedFile);
}

static void TryDelete(string path)
{
    try { if (File.Exists(path)) File.Delete(path); }
    catch (IOException) { }
}

sealed record WorkerProcess(Process Process);
