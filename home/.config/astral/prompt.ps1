# The Linux terminal's prompt: ✦ directory  branch, then ❯ (red after an error).
# Only for the "Astral" terminal profile; your own $PROFILE is loaded as usual.
[Console]::OutputEncoding = [Text.UTF8Encoding]::new()
function global:prompt {
    $ok = $?
    $code = $global:LASTEXITCODE
    $e = [char]27
    $dir = $PWD.ProviderPath
    if ($dir.StartsWith($HOME, 'OrdinalIgnoreCase')) { $dir = '~' + $dir.Substring($HOME.Length) }
    $parts = $dir.Replace('\', '/').Split('/')
    if ($parts.Count -gt 4) { $dir = $parts[0] + '/.../' + ($parts[-3..-1] -join '/') } else { $dir = $parts -join '/' }
    $branch = ''
    if (Get-Command git -ErrorAction Ignore) {
        $b = git symbolic-ref --short -q HEAD 2>$null
        if (-not $b) { $b = git rev-parse --short HEAD 2>$null }
        if ($b) { $branch = " $e[36m $b$e[0m" }
    }
    $global:LASTEXITCODE = $code
    $arrow = if ($ok) { "$e[35m" } else { "$e[31m" }
    "`n$e[34m$([char]0x2726) $e[1;94m$dir$e[0m$branch`n$arrow$([char]0x276F)$e[0m "
}
