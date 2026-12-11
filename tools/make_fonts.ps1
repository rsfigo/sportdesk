# Erzeugt die LVGL-Schriften (Montserrat + FontAwesome-Icons) nach src/fonts/
# Aufruf:  powershell -File tools\make_fonts.ps1     (benoetigt Node.js)

$root  = Split-Path $PSScriptRoot -Parent
$fdir  = Join-Path $PSScriptRoot 'fonts'
$out   = Join-Path $root 'src\fonts'
New-Item -ItemType Directory -Force $out | Out-Null

$med   = Join-Path $fdir 'Montserrat-Medium.ttf'
$bold  = Join-Path $fdir 'Montserrat-Bold.ttf'
$fa    = Join-Path $fdir 'FontAwesome5.woff'

# Text: ASCII + Latin-1 + Latin Extended-A (Umlaute, Akzente, z.B. "Atletico", "Bartlomiej") + Typografie
$text  = '0x20-0x7E,0xA0-0x17F,0x2013,0x2014,0x2019,0x201C,0x201D,0x2022,0x2026,0x20AC'
# Icons (siehe include/icons.h)
$icons = '0xF1EB,0xF013,0xF021,0xF00C,0xF00D,0xF053,0xF054,0xF015,0xF0F3,0xF091,0xF11E,0xF1E3,0xF21C,0xF017,0xF073,0xF08D,0xF005,0xF1EA,0xF186,0xF185,0xF03A,0xF04B,0xF071,0xF05A,0xF067,0xF068,0xF1F8'

function Make($name, $ttf, $size, $withIcons) {
    $conv = @('--yes', 'lv_font_conv@1.5.3', '--bpp', '4', '--size', $size, '--format', 'lvgl',
              '--lv-include', 'lvgl.h', '--lv-font-name', $name, '--no-compress',
              '--font', $ttf, '-r', $text)
    if ($withIcons) { $conv += @('--font', $fa, '-r', $icons) }
    $conv += @('-o', (Join-Path $out "$name.c"))
    & npx @conv
    if ($LASTEXITCODE -ne 0) { throw "lv_font_conv fehlgeschlagen fuer $name" }
    Write-Host "OK $name"
}

Make 'font_14' $med  14 $true
Make 'font_18' $med  18 $true
Make 'font_24' $bold 24 $true
Make 'font_32' $bold 32 $true
Make 'font_48' $bold 48 $false
