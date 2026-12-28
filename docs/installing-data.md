# Installing the data folder

BOIII needs the files in this repository's `data` folder: scripts, menus, game
settings and lookup tables. It no longer downloads them. You copy the folder by
hand and compare hashes, so you know every file is the one you reviewed.

If the folder is missing or incomplete, BOIII names the expected folder and the
first missing file, then exits. It does not go online.

## Where it goes

`%LOCALAPPDATA%\boiii\data`, for the Windows account that runs BOIII. That is
usually `C:\Users\<name>\AppData\Local\boiii\data`. A dedicated server uses the
same location.

Use the `data` folder from the same commit as your `boiii.exe`.

## Copy it

Close BOIII. Open PowerShell in the root of the repository and run:

```powershell
$source = Join-Path (Get-Location).Path 'data'
$parent = Join-Path $env:LOCALAPPDATA 'boiii'
$target = Join-Path $parent 'data'

New-Item -ItemType Directory -Force $parent | Out-Null
if (Test-Path -LiteralPath $target) {
    Rename-Item -LiteralPath $target "data.old-$(Get-Date -Format yyyyMMdd-HHmmss)"
}
Copy-Item -LiteralPath $source -Destination $target -Recurse
```

An existing folder is renamed instead of merged. Otherwise old files, such as
scripts fetched by an earlier updater, would stay and keep running. If you added
your own scripts, copy only those back from the `data.old-` folder. Delete that
folder when you no longer need it.

## Compare hashes

Run this in the same PowerShell window:

```powershell
function Get-DataHashes ($folder) {
    $root = (Resolve-Path -LiteralPath $folder).ProviderPath
    foreach ($file in Get-ChildItem -LiteralPath $root -Recurse -File -Force) {
        $hash = (
          Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256
        ).Hash
        "$hash  $($file.FullName.Substring($root.Length + 1))"
    }
}

$expected = @(Get-DataHashes $source)
$installed = @(Get-DataHashes $target)
"Expected $($expected.Count) files, installed $($installed.Count) files"
Compare-Object $expected $installed
```

The folders match when both counts are equal and nothing is printed after them.
Otherwise each line shows a file that differs:

- `<=` is in the repository but missing or different in the installed folder.
- `=>` is in the installed folder but missing or different in the repository.

A changed file appears once with each arrow.

## Other PCs

A PC without the repository can be checked against a list. On the first PC:

```powershell
Get-DataHashes $source | Set-Content data-hashes.txt
```

Take the `data` folder and `data-hashes.txt` to the other PC, for example on a
USB stick. Copy the folder to the location above, define `$target` and
`Get-DataHashes` as shown, and run:

```powershell
Compare-Object @(Get-Content data-hashes.txt) @(Get-DataHashes $target)
```
