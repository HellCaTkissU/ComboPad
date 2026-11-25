#!/bin/bash
# Сборка ComboPad.ipa для iPad. Запускать на Mac:  bash build-ipa.sh
# Нужен Xcode из App Store (один раз открыть его после установки).
# Результат — ComboPad.ipa рядом с этим файлом. Его ставят на iPad через Sideloadly.
set -euo pipefail
cd "$(dirname "$0")"

if ! xcodebuild -version >/dev/null 2>&1; then
    echo "Не найден Xcode."
    echo "1) Установите Xcode из App Store и откройте его один раз."
    echo "2) Выполните: sudo xcode-select -s /Applications/Xcode.app"
    exit 1
fi

echo "Xcode: $(xcodebuild -version | head -1)"
rm -rf build Payload ComboPad.ipa

xcodebuild \
    -project ComboPad.xcodeproj \
    -target ComboPad \
    -configuration Release \
    -sdk iphoneos \
    SYMROOT="$PWD/build" \
    CODE_SIGNING_ALLOWED=NO \
    CODE_SIGNING_REQUIRED=NO \
    CODE_SIGN_IDENTITY="" \
    build | grep -E "error|warning: |BUILD" || true

APP="build/Release-iphoneos/ComboPad.app"
if [ ! -d "$APP" ]; then
    echo "Сборка не удалась. Запустите ещё раз без фильтра, чтобы увидеть ошибки:"
    echo "  xcodebuild -project ComboPad.xcodeproj -target ComboPad -configuration Release -sdk iphoneos CODE_SIGNING_ALLOWED=NO build"
    exit 1
fi

mkdir Payload
cp -R "$APP" Payload/
zip -qry ComboPad.ipa Payload
rm -rf Payload

echo ""
echo "Готово: $PWD/ComboPad.ipa"
echo "Отправьте этот файл — его ставят на iPad через Sideloadly."
