# Keep deletion scoped to files generated here. Never follow junctions or
# interpret a path from a manifest as a deletion target.
function Assert-RegularItem($item) {
    if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) {
        throw "Refusing linked path: $($item.FullName)"
    }
}
function Get-BuildItems([string]$dir) {
    if (!(Test-Path -LiteralPath $dir)) { return }
    Assert-RegularItem (Get-Item -LiteralPath $dir -Force)
    foreach ($item in Get-ChildItem -LiteralPath $dir -Force) {
        Assert-RegularItem $item
        if ($item.PSIsContainer) { Get-BuildItems $item.FullName }
        $item
    }
}
function Get-Inventory([string]$dir) {
    $map=@{}
    $index=Join-Path $dir '.msa-generated.json'
    if (Test-Path -LiteralPath $index) {
        Assert-RegularItem (Get-Item -LiteralPath $index -Force)
        foreach ($row in (Get-Content -Raw -LiteralPath $index | ConvertFrom-Json)) {
            if ($row.path) { $map[$row.path]=$row.hash }
        }
    }
    return $map
}
function Save-Inventory([string]$dir,$existing) {
    if (!(Test-Path -LiteralPath $dir)) { return }
    $index=Join-Path $dir '.msa-generated.json'
    $rows=foreach ($item in Get-BuildItems $dir) {
        if ($item.FullName -eq $index -or $existing.ContainsKey($item.FullName)) { continue }
        $hash=if ($item.PSIsContainer) {'DIR'} else {(Get-FileHash -LiteralPath $item.FullName).Hash}
        @{path=$item.FullName.Substring($dir.Length+1);hash=$hash}
    }
    ConvertTo-Json -InputObject @($rows) -Compress | Set-Content -LiteralPath $index -Encoding UTF8
}
function Remove-BuildProducts([string]$dir) {
    $index=Join-Path $dir '.msa-generated.json'
    if (!(Test-Path -LiteralPath $index)) { return }
    $items=@(Get-BuildItems $dir)
    $map=Get-Inventory $dir
    foreach ($item in $items) {
        $name=$item.FullName.Substring($dir.Length+1)
        if (!$map.ContainsKey($name) -or $item.FullName -eq $index) { continue }
        if ($item.PSIsContainer) {
            if ($map[$name] -eq 'DIR' -and !(Get-ChildItem -LiteralPath $item.FullName -Force)) {
                [IO.Directory]::Delete($item.FullName)
            }
        } elseif ($map[$name] -eq (Get-FileHash -LiteralPath $item.FullName).Hash) {
            Remove-Item -LiteralPath $item.FullName -Force
        } else {
            Write-Warning "Kept modified file: $name"
        }
    }
    Remove-Item -LiteralPath $index -Force
    if (!(Get-ChildItem -LiteralPath $dir -Force)) { [IO.Directory]::Delete($dir) }
}
