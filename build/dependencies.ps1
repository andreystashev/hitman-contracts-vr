function Find-ContractsToolchain {
    param([string]$Root, [string]$Directory)
    if(-not $Directory){$Directory=$env:VR_TOOLCHAIN}
    if($Directory){return [IO.Path]::GetFullPath($Directory)}
    $local=Join-Path $Root 'tools'
    if(Test-Path -LiteralPath $local -PathType Container){
        $toolchain=Get-ChildItem -LiteralPath $local -Directory -Filter 'llvm-mingw-*' |
            Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName 'bin/i686-w64-mingw32-clang++.exe') -PathType Leaf } |
            Sort-Object Name -Descending | Select-Object -First 1
        if($toolchain){return $toolchain.FullName}
    }
}

function Find-ContractsMetaInclude {
    param([string]$Directory)
    if(-not $Directory){$Directory=$env:CONTRACTS_META_SDK}
    if(-not $Directory){return}
    $Directory=[IO.Path]::GetFullPath($Directory)
    foreach($candidate in @($Directory,(Join-Path $Directory 'LibOVR/Include'),(Join-Path $Directory 'Include'))){
        if((Test-Path -LiteralPath (Join-Path $candidate 'OVR_CAPI.h') -PathType Leaf) -and
           (Test-Path -LiteralPath (Join-Path $candidate 'OVR_CAPI_D3D.h') -PathType Leaf)){return $candidate}
    }
    throw 'The Meta PC SDK directory must contain LibOVR headers. See the build instructions.'
}
