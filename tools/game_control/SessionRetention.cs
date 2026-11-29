using System.ComponentModel;
using System.Diagnostics;
using System.IO.Compression;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;

internal sealed record SessionRetentionSummary(
    int RemovedSessions,
    long RemovedLogicalBytes,
    int StateArchivesWritten,
    int ProtectedSessions,
    int RetainedFailureSessions,
    IReadOnlyList<string> RemovedSessionIds);

internal static class SessionRetentionPolicy
{
    private static readonly object Gate = new();
    private static readonly TimeSpan OrdinaryGrace = TimeSpan.FromDays(14);
    private static readonly TimeSpan FailureRetention = TimeSpan.FromDays(180);
    private const int MaxOrdinarySessions = 100;
    private const long MaxOrdinaryLogicalBytes = 8L * 1024 * 1024 * 1024;
    private const long MaxSessionStateBytes = 256L * 1024 * 1024;
    private const long MaxRetainedStateBytes = 2L * 1024 * 1024 * 1024;
    private const long MaxReportScanBytes = 256L * 1024 * 1024;
    private static readonly HashSet<string> ScreenshotExtensions = new(StringComparer.OrdinalIgnoreCase)
        { ".png", ".tga", ".bmp", ".jpg", ".jpeg" };
    private static readonly HashSet<string> TransientExtensions = new(StringComparer.OrdinalIgnoreCase)
        { ".log", ".txt", ".tmp" };
    private static readonly HashSet<string> RetainedExtensions = new(StringComparer.OrdinalIgnoreCase)
        { ".cfg", ".gsc", ".map", ".csv", ".svg", ".iwi", ".dds", ".zone", ".xmodel_export", ".ff", ".json", ".txt" };

    private sealed record Candidate(string Id, string Directory, int ProcessId, DateTime ProcessStartTimeUtc,
        DateTimeOffset ExitedAtUtc, DateTimeOffset LastTouchedUtc, long LogicalBytes, bool IsFailure,
        IReadOnlyList<(string FullPath, string RelativePath, long Length)> StateFiles,
        string ManifestText, string ExitReportText);

    internal static SessionRetentionSummary Sweep(string sessionRoot, string reportsRoot, string retainedStateRoot, string logPath)
    {
        lock (Gate)
        {
            var removedIds = new List<string>();
            var removedBytes = 0L;
            var stateArchives = 0;
            var protectedCount = 0;
            var retainedFailures = 0;
            try
            {
                if (!Directory.Exists(sessionRoot))
                    return new(0, 0, 0, 0, 0, removedIds);

                var references = TryReadReportReferences(reportsRoot, out var reportScanComplete);
                if (!reportScanComplete)
                    return new(0, 0, 0, Directory.EnumerateDirectories(sessionRoot).Count(), 0, removedIds);

                var ordinary = new List<Candidate>();
                var failures = new List<Candidate>();
                foreach (var directory in Directory.EnumerateDirectories(sessionRoot, "*", SearchOption.TopDirectoryOnly))
                {
                    if (IsReparsePoint(directory)) { protectedCount++; continue; }
                    if (!TryReadCandidate(directory, sessionRoot, references, out var candidate, out var kind))
                    {
                        if (kind == "protected") protectedCount++;
                        continue;
                    }
                    if (candidate!.IsFailure)
                    {
                        failures.Add(candidate);
                        retainedFailures++;
                    }
                    else ordinary.Add(candidate);
                }

                // Recheck reports immediately before pruning so a newly written investigation report protects its sessions.
                var latestReferences = TryReadReportReferences(reportsRoot, out var finalReportScanComplete);
                if (!finalReportScanComplete)
                    return new(0, 0, 0, Directory.EnumerateDirectories(sessionRoot).Count(), retainedFailures, removedIds);
                references.UnionWith(latestReferences);
                ordinary.RemoveAll(item => references.Contains(item.Id));
                failures.RemoveAll(item => references.Contains(item.Id));

                // Ordinary successful runs get a 14-day grace period. The count/size cap
                // removes the oldest ordinary runs sooner only when the pool exceeds its bound.
                ordinary.Sort((a, b) => a.ExitedAtUtc.CompareTo(b.ExitedAtUtc));
                var ordinaryBytes = ordinary.Sum(item => item.LogicalBytes);
                foreach (var candidate in ordinary.ToArray())
                {
                    var overLimit = ordinary.Count > MaxOrdinarySessions || ordinaryBytes > MaxOrdinaryLogicalBytes;
                    if (DateTimeOffset.UtcNow - candidate.LastTouchedUtc < TimeSpan.FromHours(48))
                    {
                        protectedCount++;
                        continue;
                    }
                    if (!overLimit && DateTimeOffset.UtcNow - Max(candidate.ExitedAtUtc, candidate.LastTouchedUtc) < OrdinaryGrace)
                    {
                        protectedCount++;
                        continue;
                    }
                    if (!TryPrune(candidate, retainedStateRoot, logPath, out var stateArchived))
                    {
                        protectedCount++;
                        continue;
                    }
                    ordinary.Remove(candidate);
                    ordinaryBytes -= candidate.LogicalBytes;
                    removedIds.Add(candidate.Id);
                    removedBytes += candidate.LogicalBytes;
                    if (stateArchived) stateArchives++;
                }

                // Failed sessions retain crash and hang evidence for 180 days. Report-cited
                // and explicitly retained sessions are excluded earlier and remain indefinitely.
                foreach (var candidate in failures)
                {
                    if (DateTimeOffset.UtcNow - Max(candidate.ExitedAtUtc, candidate.LastTouchedUtc) < FailureRetention)
                        continue;
                    if (!TryPrune(candidate, retainedStateRoot, logPath, out var stateArchived))
                    {
                        protectedCount++;
                        continue;
                    }
                    removedIds.Add(candidate.Id);
                    removedBytes += candidate.LogicalBytes;
                    if (stateArchived) stateArchives++;
                    retainedFailures--;
                }
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException or InvalidOperationException or ArgumentException)
            {
                TryWriteLog(logPath, $"Retention sweep stopped safely: {ex.GetType().Name}: {ex.Message}");
            }

            var summary = new SessionRetentionSummary(removedIds.Count, removedBytes, stateArchives,
                protectedCount, retainedFailures, removedIds);
            TryWriteLog(logPath, JsonSerializer.Serialize(new
            {
                atUtc = DateTimeOffset.UtcNow,
                policy = new { ordinaryGraceDays = 14, maxOrdinarySessions = MaxOrdinarySessions,
                    maxOrdinaryLogicalBytes = MaxOrdinaryLogicalBytes, failureRetentionDays = 180,
                    maxRetainedStateBytes = MaxRetainedStateBytes },
                summary
            }));
            return summary;
        }
    }

    internal static bool TryMarkRetained(string sessionId, string reason, string sessionDirectory, out string error)
    {
        lock (Gate) return TryMarkRetainedLocked(sessionId, reason, sessionDirectory, out error);
    }

    private static bool TryMarkRetainedLocked(string sessionId, string reason, string sessionDirectory, out string error)
    {
        error = string.Empty;
        if (!Guid.TryParse(sessionId, out _) || reason.Length is < 1 or > 1000)
        {
            error = "session_id must be a GUID and reason must contain 1 to 1000 characters.";
            return false;
        }
        try
        {
            var marker = Path.Combine(sessionDirectory, "retention.json");
            var json = JsonSerializer.Serialize(new { sessionId, reason, retainedAtUtc = DateTimeOffset.UtcNow });
            WriteAtomic(marker + ".tmp", marker, json);
            return true;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException)
        {
            error = ex.Message;
            return false;
        }
    }

    internal static bool TryReleaseRetention(string sessionDirectory, out string error)
    {
        lock (Gate) return TryReleaseRetentionLocked(sessionDirectory, out error);
    }

    private static bool TryReleaseRetentionLocked(string sessionDirectory, out string error)
    {
        error = string.Empty;
        try
        {
            var marker = Path.Combine(sessionDirectory, "retention.json");
            if (File.Exists(marker)) File.Delete(marker);
            return true;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException)
        {
            error = ex.Message;
            return false;
        }
    }

    private static HashSet<string> TryReadReportReferences(string reportRoot, out bool complete)
    {
        complete = true;
        var ids = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        if (!Directory.Exists(reportRoot))
            return ids;
        var pattern = new Regex(@"mcp-sessions[\\/]([0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12})",
            RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);
        long bytesRead = 0;
        try
        {
            foreach (var path in EnumerateFilesWithoutReparse(reportRoot))
            {
                var extension = Path.GetExtension(path);
                if (!extension.Equals(".md", StringComparison.OrdinalIgnoreCase) &&
                    !extension.Equals(".txt", StringComparison.OrdinalIgnoreCase)) continue;
                var info = new FileInfo(path);
                bytesRead += info.Length;
                if (bytesRead > MaxReportScanBytes)
                {
                    complete = false;
                    return ids;
                }
                var text = File.ReadAllText(path);
                foreach (Match match in pattern.Matches(text)) ids.Add(match.Groups[1].Value);
            }
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException)
        {
            complete = false;
        }
        return ids;
    }

    private static bool TryReadCandidate(string directory, string sessionRoot, HashSet<string> references,
        out Candidate? candidate, out string kind)
    {
        candidate = null;
        kind = "protected";
        var fullRoot = Path.GetFullPath(sessionRoot).TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar;
        var fullDirectory = Path.GetFullPath(directory);
        var id = Path.GetFileName(fullDirectory);
        if (!Guid.TryParse(id, out _) || !fullDirectory.StartsWith(fullRoot, StringComparison.OrdinalIgnoreCase) ||
            !string.Equals(Path.GetDirectoryName(fullDirectory)?.TrimEnd(Path.DirectorySeparatorChar),
                fullRoot.TrimEnd(Path.DirectorySeparatorChar), StringComparison.OrdinalIgnoreCase) ||
            references.Contains(id) || File.Exists(Path.Combine(fullDirectory, "retention.json")))
            return false;

        var manifestPath = Path.Combine(fullDirectory, "session_manifest.json");
        var exitPath = Path.Combine(fullDirectory, "exit_report.json");
        if (!File.Exists(manifestPath) || !File.Exists(exitPath)) return false;
        string manifestText;
        string exitText;
        int pid;
        DateTime startUtc;
        bool owned;
        int? exitCode;
        DateTimeOffset? exitedAt;
        try
        {
            manifestText = File.ReadAllText(manifestPath);
            exitText = File.ReadAllText(exitPath);
            using var manifest = JsonDocument.Parse(manifestText);
            using var exit = JsonDocument.Parse(exitText);
            var m = manifest.RootElement;
            var e = exit.RootElement;
            owned = m.TryGetProperty("mcpOwned", out var ownedValue) && ownedValue.ValueKind == JsonValueKind.True;
            if (!owned || !string.Equals(m.GetProperty("sessionId").GetString(), id, StringComparison.OrdinalIgnoreCase)) return false;
            pid = m.GetProperty("processId").GetInt32();
            startUtc = m.GetProperty("processStartTimeUtc").GetDateTime().ToUniversalTime();
            if (!e.TryGetProperty("exitCode", out var code) || code.ValueKind != JsonValueKind.Number) return false;
            exitCode = code.GetInt32();
            exitedAt = e.TryGetProperty("exitedAtUtc", out var exited) && exited.ValueKind == JsonValueKind.String
                ? exited.GetDateTimeOffset() : new DateTimeOffset(Directory.GetLastWriteTimeUtc(fullDirectory), TimeSpan.Zero);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException or InvalidOperationException or ArgumentException or FormatException)
        {
            return false;
        }

        var processState = CheckProcess(pid, startUtc, manifestText);
        if (processState != ProcessState.Exited) return false;

        var logicalBytes = 0L;
        var lastTouchedUtc = new DateTimeOffset(Directory.GetLastWriteTimeUtc(fullDirectory), TimeSpan.Zero);
        var failure = exitCode is not 0;
        var stateFiles = new List<(string FullPath, string RelativePath, long Length)>();
        try
        {
            foreach (var path in EnumerateFilesWithoutReparse(fullDirectory))
            {
                var info = new FileInfo(path);
                var touchedUtc = new DateTimeOffset(info.LastWriteTimeUtc, TimeSpan.Zero);
                if (touchedUtc > lastTouchedUtc) lastTouchedUtc = touchedUtc;
                logicalBytes += info.Length;
                var extension = info.Extension;
                if (extension.Equals(".dmp", StringComparison.OrdinalIgnoreCase) ||
                    extension.Equals(".mdmp", StringComparison.OrdinalIgnoreCase) ||
                    extension.Equals(".trace", StringComparison.OrdinalIgnoreCase) ||
                    info.Name.EndsWith(".stack.txt", StringComparison.OrdinalIgnoreCase) ||
                    info.Name.StartsWith("crash-", StringComparison.OrdinalIgnoreCase) ||
                    info.Name.Contains("exception", StringComparison.OrdinalIgnoreCase))
                    failure = true;

                if (IsUniqueStateFile(fullDirectory, path))
                    stateFiles.Add((path, Path.GetRelativePath(fullDirectory, path), info.Length));
                else if (!IsKnownTransientFile(path))
                    return false;
            }
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException)
        {
            return false;
        }

        kind = failure ? "failure" : "ordinary";
        candidate = new Candidate(id, fullDirectory, pid, startUtc, exitedAt!.Value, lastTouchedUtc, logicalBytes, failure, stateFiles, manifestText, exitText);
        return true;
    }

    private static IEnumerable<string> EnumerateFilesWithoutReparse(string root)
    {
        var pending = new Stack<string>();
        pending.Push(Path.GetFullPath(root));
        while (pending.Count > 0)
        {
            var current = pending.Pop();
            foreach (var entry in Directory.EnumerateFileSystemEntries(current))
            {
                var attributes = File.GetAttributes(entry);
                if ((attributes & FileAttributes.ReparsePoint) != 0)
                    throw new IOException($"Retention encountered a reparse point and stopped safely: {entry}");
                if ((attributes & FileAttributes.Directory) != 0) pending.Push(entry);
                else yield return entry;
            }
        }
    }

    private static bool IsReparsePoint(string path)
    {
        try { return (File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0; }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { return true; }
    }

    private static bool IsKnownTransientFile(string path)
    {
        var name = Path.GetFileName(path);
        var extension = Path.GetExtension(path);
        return name.Equals("servercache.dat", StringComparison.OrdinalIgnoreCase) ||
            name.Equals("retention.json", StringComparison.OrdinalIgnoreCase) ||
            extension.Equals(".log", StringComparison.OrdinalIgnoreCase) ||
            extension.Equals(".tmp", StringComparison.OrdinalIgnoreCase) ||
            extension.Equals(".cache", StringComparison.OrdinalIgnoreCase) ||
            extension.Equals(".tlog", StringComparison.OrdinalIgnoreCase) ||
            extension.Equals(".png", StringComparison.OrdinalIgnoreCase) ||
            extension.Equals(".tga", StringComparison.OrdinalIgnoreCase) ||
            extension.Equals(".bmp", StringComparison.OrdinalIgnoreCase) ||
            extension.Equals(".jpg", StringComparison.OrdinalIgnoreCase) ||
            extension.Equals(".jpeg", StringComparison.OrdinalIgnoreCase);
    }

    private enum ProcessState { Exited, Running, Unknown }

    private static ProcessState CheckProcess(int processId, DateTime startTimeUtc, string manifestJson)
    {
        try
        {
            using var process = Process.GetProcessById(processId);
            var sameStart = process.StartTime.ToUniversalTime() == startTimeUtc;
            using var document = JsonDocument.Parse(manifestJson);
            var exePath = Path.GetFullPath(document.RootElement.GetProperty("executablePath").GetString()!);
            var sameExe = string.Equals(Path.GetFullPath(process.MainModule?.FileName ?? string.Empty), exePath,
                StringComparison.OrdinalIgnoreCase);
            return sameStart && sameExe && !process.HasExited ? ProcessState.Running : ProcessState.Exited;
        }
        catch (ArgumentException) { return ProcessState.Exited; }
        catch (Exception ex) when (ex is InvalidOperationException or Win32Exception or NotSupportedException or UnauthorizedAccessException or JsonException or FormatException)
        { return ProcessState.Unknown; }
    }

    private static bool IsUniqueStateFile(string sessionDirectory, string path)
    {
        var relative = Path.GetRelativePath(sessionDirectory, path);
        var normalized = relative.Replace(Path.AltDirectorySeparatorChar, Path.DirectorySeparatorChar);
        if (normalized.StartsWith(Path.Combine("home", "mp", "players", "profiles") + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase) ||
            normalized.StartsWith(Path.Combine("home", "sp", "players", "profiles") + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase) ||
            normalized.Equals(Path.Combine("home", "shared_settings.cfg"), StringComparison.OrdinalIgnoreCase) ||
            normalized.Contains(Path.Combine("scriptdata", "map_source"), StringComparison.OrdinalIgnoreCase))
            return true;

        var extension = Path.GetExtension(path);
        return RetainedExtensions.Contains(extension) ||
            Path.GetFileName(path).Equals("mpdata", StringComparison.OrdinalIgnoreCase);
    }

    private static bool TryPrune(Candidate candidate, string retainedStateRoot, string logPath, out bool stateArchived)
    {
        stateArchived = false;
        try
        {
            if (File.Exists(Path.Combine(candidate.Directory, "retention.json")) || IsReparsePoint(candidate.Directory) ||
                CheckProcess(candidate.ProcessId, candidate.ProcessStartTimeUtc, candidate.ManifestText) != ProcessState.Exited)
                return false;
            var newestWriteUtc = Directory.GetLastWriteTimeUtc(candidate.Directory);
            foreach (var path in EnumerateFilesWithoutReparse(candidate.Directory))
            {
                var writeUtc = File.GetLastWriteTimeUtc(path);
                if (writeUtc > newestWriteUtc) newestWriteUtc = writeUtc;
            }
            if (DateTimeOffset.UtcNow - new DateTimeOffset(newestWriteUtc, TimeSpan.Zero) < TimeSpan.FromHours(48))
                return false;
            var fullRoot = Path.GetFullPath(Path.GetDirectoryName(candidate.Directory)!);
            var expectedRoot = Path.GetFullPath(Path.Combine(fullRoot, candidate.Id));
            if (!string.Equals(expectedRoot, Path.GetFullPath(candidate.Directory), StringComparison.OrdinalIgnoreCase) ||
                !Guid.TryParse(candidate.Id, out _)) return false;

            if (candidate.StateFiles.Count > 0)
            {
                if (!TryArchiveState(candidate, retainedStateRoot)) return false;
                stateArchived = true;
            }

            Directory.Delete(candidate.Directory, recursive: true);
            TryWriteLog(logPath, $"pruned session={candidate.Id}; reason={(candidate.IsFailure ? "failure-evidence-expired" : "ordinary-success-retention")}; logicalBytes={candidate.LogicalBytes}; stateArchived={stateArchived}");
            return true;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException or InvalidOperationException)
        {
            TryWriteLog(logPath, $"kept session={candidate.Id}; prune failed: {ex.GetType().Name}: {ex.Message}");
            return false;
        }
    }

    private static bool TryArchiveState(Candidate candidate, string retainedStateRoot)
    {
        var stateRoot = Path.GetFullPath(retainedStateRoot);
        var objectRoot = Path.Combine(stateRoot, "objects");
        var indexRoot = Path.Combine(stateRoot, "sessions");
        var indexPath = Path.Combine(indexRoot, candidate.Id + ".json");
        if ((Directory.Exists(stateRoot) && IsReparsePoint(stateRoot)) ||
            (Directory.Exists(objectRoot) && IsReparsePoint(objectRoot)) ||
            (Directory.Exists(indexRoot) && IsReparsePoint(indexRoot))) return false;
        Directory.CreateDirectory(objectRoot);
        Directory.CreateDirectory(indexRoot);
        var totalExisting = Directory.EnumerateFiles(objectRoot, "*.blob", SearchOption.AllDirectories)
            .Sum(path => new FileInfo(path).Length);
        long newBytes = 0;
        var entries = new List<object>();
        foreach (var item in candidate.StateFiles)
        {
            var hash = HashFile(item.FullPath);
            var blob = Path.Combine(objectRoot, hash[..2], hash + ".blob");
            if (!File.Exists(blob)) newBytes += item.Length;
            entries.Add(new { relativePath = item.RelativePath.Replace(Path.DirectorySeparatorChar, '/'), sha256 = hash, sizeBytes = item.Length });
        }
        if (candidate.StateFiles.Sum(item => item.Length) > MaxSessionStateBytes || totalExisting + newBytes > MaxRetainedStateBytes)
            return false;

        var tempIndex = indexPath + ".tmp";
        try
        {
            foreach (var item in candidate.StateFiles)
            {
                var hash = HashFile(item.FullPath);
                var blob = Path.Combine(objectRoot, hash[..2], hash + ".blob");
                if (File.Exists(blob))
                {
                    if (new FileInfo(blob).Length != item.Length ||
                        !string.Equals(HashFile(blob), hash, StringComparison.OrdinalIgnoreCase)) return false;
                    continue;
                }
                Directory.CreateDirectory(Path.GetDirectoryName(blob)!);
                var tempBlob = blob + ".tmp";
                using (var input = new FileStream(item.FullPath, FileMode.Open, FileAccess.Read, FileShare.Read))
                using (var output = new FileStream(tempBlob, FileMode.CreateNew, FileAccess.Write, FileShare.None))
                {
                    input.CopyTo(output);
                    output.Flush(flushToDisk: true);
                }
                if (!string.Equals(HashFile(tempBlob), hash, StringComparison.OrdinalIgnoreCase))
                {
                    File.Delete(tempBlob);
                    return false;
                }
                File.Move(tempBlob, blob, overwrite: false);
            }

            var index = JsonSerializer.Serialize(new
            {
                sessionId = candidate.Id,
                originalDirectory = candidate.Directory,
                archivedAtUtc = DateTimeOffset.UtcNow,
                reason = candidate.IsFailure ? "expired-unreferenced-failure" : "ordinary-session-retention",
                manifest = JsonDocument.Parse(candidate.ManifestText).RootElement.Clone(),
                exitReport = JsonDocument.Parse(candidate.ExitReportText).RootElement.Clone(),
                files = entries
            });
            WriteAtomic(tempIndex, indexPath, index);
            return true;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidOperationException or JsonException or ArgumentException)
        {
            TryDelete(tempIndex);
            TryWriteLog(Path.Combine(stateRoot, "retention.log"), $"failed to archive state for session={candidate.Id}: {ex.GetType().Name}: {ex.Message}");
            return false;
        }
    }

    private static DateTimeOffset Max(DateTimeOffset left, DateTimeOffset right) => left >= right ? left : right;

    private static string HashFile(string path)
    {
        using var stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read);
        return Convert.ToHexString(SHA256.HashData(stream)).ToLowerInvariant();
    }

    private static void WriteAtomic(string tempPath, string destinationPath, string contents)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(destinationPath)!);
        File.WriteAllText(tempPath, contents, Encoding.UTF8);
        using (var stream = new FileStream(tempPath, FileMode.Open, FileAccess.ReadWrite, FileShare.Read))
            stream.Flush(flushToDisk: true);
        if (File.Exists(destinationPath)) File.Replace(tempPath, destinationPath, null);
        else File.Move(tempPath, destinationPath);
    }

    private static void TryDelete(string path)
    {
        try { if (File.Exists(path)) File.Delete(path); } catch (IOException) { }
    }

    private static void TryWriteLog(string path, string line)
    {
        try
        {
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            File.AppendAllText(path, $"{DateTimeOffset.UtcNow:O} {line}{Environment.NewLine}", Encoding.UTF8);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException) { }
    }
}
