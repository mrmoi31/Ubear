# Construit le jeu Android avec Gradle (android/) :
#   HubBear.apk : installable directement sur un téléphone (adb install -r HubBear.apk)
#   HubBear.aab : à envoyer sur la Google Play Console
# Signature : android/keystore.properties (clé d'upload), sinon clé de debug.
$ErrorActionPreference = "Stop"
$root = $PSScriptRoot
$sdk = if ($env:ANDROID_HOME) { $env:ANDROID_HOME } else { "$env:LOCALAPPDATA\Android\Sdk" }
$jdk = (Get-ChildItem "C:\Program Files\Eclipse Adoptium" -Directory | Sort-Object Name -Descending | Select-Object -First 1).FullName
$env:JAVA_HOME = $jdk
$env:ANDROID_HOME = $sdk

# Emplacement du SDK pour Gradle (fichier local, hors Git)
$local = "$root\android\local.properties"
if (-not (Test-Path $local)) { "sdk.dir=$($sdk.Replace('\', '/'))" | Set-Content -Encoding ascii $local }
if (-not (Test-Path "$root\android\keystore.properties")) {
    Write-Warning "android/keystore.properties absent : signature de debug, l'AAB sera refusé par Google Play."
}

# Sauvegardes de test du PC : ne doivent pas partir dans le paquet (aussi filtrées par Gradle)
Get-ChildItem "$root\assets" -Recurse -Filter "hubbear_save*.txt" | Remove-Item -Force

Push-Location "$root\android"
try {
    $ErrorActionPreference = "Continue"   # javac/Gradle écrivent leurs avertissements sur stderr : seul le code de sortie compte
    & .\gradlew.bat --no-daemon assembleRelease bundleRelease
    $ErrorActionPreference = "Stop"
    if ($LASTEXITCODE -ne 0) { throw "Echec Gradle ($LASTEXITCODE)" }
} finally { Pop-Location }

Copy-Item "$root\android\app\build\outputs\apk\release\app-release.apk" "$root\HubBear.apk" -Force
Copy-Item "$root\android\app\build\outputs\bundle\release\app-release.aab" "$root\HubBear.aab" -Force
foreach ($f in "HubBear.apk", "HubBear.aab") {
    Write-Host "$f pret : $root\$f ($([math]::Round((Get-Item "$root\$f").Length / 1MB, 1)) Mo)"
}
