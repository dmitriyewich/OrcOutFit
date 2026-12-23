#pragma once

#include <string>

#define ORC_UI_TEXTS(X) \
    X(WindowTitle, "OrcOutFit", "OrcOutFit") \
    X(Language, "Язык", "Language") \
    X(LanguageRussian, "Русский", "Russian") \
    X(LanguageEnglish, "English", "English") \
    X(Interface, "Интерфейс", "Interface") \
    X(UiAutoScale, "Автомасштаб интерфейса", "Auto-scale UI") \
    X(UiScale, "Масштаб интерфейса", "UI scale") \
    X(UiFontSize, "Размер шрифта", "Font size") \
    X(Activation, "Активация меню", "Menu activation") \
    X(MainIniAutosave, "Настройки сохраняются автоматически", "Settings save automatically") \
    X(MainIniAutosavePending, "Сохраняем настройки…", "Saving settings…") \
    X(MainIniAutosaveError, "Не удалось записать OrcOutFit.ini. Запись будет повторена.", "Could not write OrcOutFit.ini. Retrying.") \
    X(MainIniReloadBlocked, "Сначала требуется сохранить текущие настройки OrcOutFit.ini. Запись будет повторена.", "The current OrcOutFit.ini settings must be saved before reloading. Retrying the write.") \
    X(MainIniReadFailed, "Ошибка чтения OrcOutFit.ini. Текущие настройки всё ещё действуют.", "Could not read OrcOutFit.ini. The current settings remain active.") \
    X(FileWriteSucceeded, "Записано в INI", "Written to INI") \
    X(FileWriteFailed, "Не удалось записать в INI", "Could not write to INI") \
    X(IniReloaded, "Настройки перечитаны", "Settings reloaded") \
    X(TextureBindingDeleted, "Привязка удалена из INI", "Binding removed from INI") \
    X(TextureBindingNeedsNick, "Укажите хотя бы один ник", "Enter at least one nickname") \
    X(InvalidWeaponPreset, "Проверьте значения позы оружия", "Check the weapon pose values") \
    X(TabMain, "Главная", "Main") \
    X(TabWeapons, "Оружие", "Weapons") \
    X(TabWeaponRender, "Рендер оружия", "Weapon render") \
    X(TabWeaponHeld, "В руке", "Held") \
    X(WeaponHeldTabHint, "Коррекция позы оружия в руках (смещение/поворот/масштаб поверх IK) хранится в том же файле OrcOutFit\\Weapons\\<скин>.ini, ключи Held*. Только для ped с DFF этого скина; в OrcOutFit.ini не пишется. Оси как у «Рендер оружия» на теле.", "Held-weapon pose tweak (offset/rotation/scale on top of IK) is stored in the same OrcOutFit\\Weapons\\<skin>.ini using Held* keys. Only for peds whose skin DFF matches; not written to OrcOutFit.ini. Axes match body weapon offsets.") \
    X(HeldAdjustEnabled, "Коррекция в руке", "Held adjustment") \
    X(CustomWeaponVariant, "Вариант кастомного оружия", "Custom weapon variant") \
    X(DefaultHeldPose, "Базовая поза (без варианта)", "Default held pose (no variant)") \
    X(NoCustomVariantForWeapon, "Для этого оружия не найдено кастомных вариантов.", "No custom variants found for this weapon.") \
    X(WeaponPresetOverwriteHint, "Сохранение из UI перезаписывает файл пресета целиком, но в него попадают только секции оружия, которые отличаются от глобального OrcOutFit.ini и от выключенной коррекции в руках (Held). При ручных правках держите копию.", "Saving from the UI replaces the whole skin preset .ini, but only weapon sections that differ from global OrcOutFit.ini and from the default held pose (Held off, scale 1.0) are written. Keep a backup if you edit by hand.") \
    X(TabWeaponReplacement, "Замена оружия", "Weapon replacement") \
    X(TabWeaponSounds, "Звуки", "Sounds") \
    X(EnableCustomWeaponSounds, "Кастомные звуки оружия (OpenAL)", "Custom weapon sounds (OpenAL)") \
    X(CustomWeaponSoundGain, "Громкость (близко / loop)", "Volume (close / loop)") \
    X(CustomWeaponSoundDistantThreshold, "Порог distant от камеры (м)", "Distant threshold from camera (m)") \
    X(CustomWeaponSoundMaxAlternatives, "Макс. альтернатив (_shootN)", "Max alternatives (_shootN)") \
    X(CustomWeaponSoundDistantGain, "Громкость distant", "Distant volume") \
    X(WeaponSoundHint, "Файлы рядом с DFF замены: <stem>_suffix, затем короткое имя (например shoot.wav). Для выстрела также подходит <stem>.wav. Расширения .wav / .mp3 / .flac / .ogg. Близкие одиночные звуки игрока звучат в 2D, остальные звуки и циклы — в 3D. MaxDist отсчитывается от камеры.", "Files beside the replacement DFF: <stem>_suffix, then the short name (e.g. shoot.wav). Gunshots also accept <stem>.wav. Extensions: .wav / .mp3 / .flac / .ogg. Local close one-shots are 2D. Other sounds and loops use 3D with MaxDist measured from the camera.") \
    X(WeaponSoundDistantGainHint, "0 — та же громкость, что «Громкость (близко / loop)».", "0 — same volume as «Volume (close / loop)».") \
    X(WeaponAudioEfxReverb, "Reverb (OpenAL EFX) для world-источников", "Reverb (OpenAL EFX) for world sources") \
    X(WeaponAudioEfxInteriorOnly, "Reverb только в интерьерах (currArea)", "Reverb in interiors only (currArea)") \
    X(WeaponSoundEarShotHint, "Не используйте EarShot.asi вместе с кастомными звуками OrcOutFit — возможен двойной OpenAL и Miles.", "Do not run EarShot.asi alongside OrcOutFit custom weapon audio — double OpenAL / Miles is possible.") \
    X(WeaponSoundNeedsReplacementHint, "Замена оружия выключена — кастомные WAV не подставятся, пока не включите «Замена оружия».", "Weapon replacement is off — custom WAVs will not apply until you enable «Weapon replacement».") \
    X(RescanWeaponSoundCache, "Сбросить кеш звуков", "Clear audio cache") \
    X(TabObjects, "Объекты", "Objects") \
    X(TabSkins, "Скины", "Skins") \
    X(TabSettings, "Настройки", "Settings") \
    X(TabCustomObjects, "Кастомные объекты", "Custom objects") \
    X(TabStandardObjects, "Стандартные объекты", "Standard objects") \
    X(TabCustomSkins, "Кастомные скины", "Custom skins") \
    X(TabStandardSkins, "Стандартные скины", "Standard skins") \
    X(TabRandomSkins, "Рандомные скины", "Random skins") \
    X(TabTexture, "Текстуры", "Texture") \
    X(TabWeaponTextures, "Текстуры", "Textures") \
    X(BoneNone, "(нет)", "(none)") \
    X(BoneRoot, "Корень", "Root") \
    X(BonePelvis, "Таз", "Pelvis") \
    X(BoneSpine1, "Позвоночник 1", "Spine1") \
    X(BoneSpine, "Позвоночник", "Spine") \
    X(BoneNeck, "Шея", "Neck") \
    X(BoneHead, "Голова", "Head") \
    X(BoneRightClavicle, "Правая ключица", "R Clavicle") \
    X(BoneRightUpperArm, "Правое плечо", "R UpperArm") \
    X(BoneRightForearm, "Правое предплечье", "R Forearm") \
    X(BoneRightHand, "Правая кисть", "R Hand") \
    X(BoneLeftClavicle, "Левая ключица", "L Clavicle") \
    X(BoneLeftUpperArm, "Левое плечо", "L UpperArm") \
    X(BoneLeftForearm, "Левое предплечье", "L Forearm") \
    X(BoneLeftHand, "Левая кисть", "L Hand") \
    X(BoneLeftThigh, "Левое бедро", "L Thigh") \
    X(BoneLeftCalf, "Левая голень", "L Calf") \
    X(BoneLeftFoot, "Левая ступня", "L Foot") \
    X(BoneRightThigh, "Правое бедро", "R Thigh") \
    X(BoneRightCalf, "Правая голень", "R Calf") \
    X(BoneRightFoot, "Правая ступня", "R Foot") \
    X(WeaponCondition, "Условие по оружию", "Weapon condition") \
    X(WeaponConditionHint, "Выберите оружие, при котором объект будет показываться. Если ничего не выбрано, объект показывается всегда.", "Select weapon(s) that enable this object. If none selected, object renders always.") \
    X(AnySelectedWeapon, "Любое выбранное оружие", "Any selected weapon") \
    X(AllSelectedWeapons, "Все выбранные виды оружия", "All selected weapons") \
    X(HideSelectedWeapons, "Скрывать выбранное оружие на теле, когда показывается объект", "Hide selected weapon(s) on body when object renders") \
    X(ClearWeaponSelection, "Очистить выбор оружия", "Clear weapon selection") \
    X(PluginEnabled, "Плагин включен", "Plugin enabled") \
    X(ToggleKey, "Клавиша меню (SP / опционально SA:MP)", "Toggle key (SP / optional in SA:MP)") \
    X(ToggleKeyHelp, "Нажмите на текущую клавишу, чтобы изменить её. При переключении меню клавиша передаётся и игре. В SA:MP клавиша работает только если включена опция ниже; иначе используйте чат-команду.", "Click the current key to change it. When toggling the menu, the key is also passed to the game. In SA:MP the key works only when the option below is enabled; otherwise use the chat command.") \
    X(ToggleKeyCaptureTitle, "Назначить клавишу меню", "Set menu key") \
    X(ToggleKeyCapturePrompt, "Нажмите одну клавишу без модификаторов. Esc — отмена.", "Press a single key without modifiers. Esc cancels.") \
    X(ToggleKeyReset, "Вернуть F7", "Reset to F7") \
    X(ToggleKeyCancel, "Отмена", "Cancel") \
    X(ChatCommand, "Команда чата (SA:MP)", "Chat command (SA:MP)") \
    X(SampAllowToggleKey, "SA:MP: также разрешить клавишу меню", "SA:MP: also allow toggle key") \
    X(Features, "Функции", "Features") \
    X(RenderWeaponsForAllPeds, "Рисовать оружие у всех ped", "Render weapons for all peds") \
    X(RenderObjectsForAllPeds, "Рисовать объекты у всех ped", "Render objects for all peds") \
    X(AllPedsRadius, "Радиус всех ped (м)", "All peds radius (m)") \
    X(ConsiderWeaponSkills, "Учитывать навыки оружия (dual wield)", "Consider weapon skills (dual wield)") \
    X(RenderCustomObjects, "Показывать кастомные объекты (папка Objects)", "Render custom objects (Objects folder)") \
    X(RenderStandardObjects, "Показывать стандартные объекты (ID игры)", "Render standard objects (game IDs)") \
    X(SkinMode, "Режим скинов", "Skin mode") \
    X(UnsupportedSampNickBinding, "Неподдерживаемая сборка SA:MP - привязка по нику неактивна (режим SP).", "Unsupported SA:MP build - nick binding inactive (SP mode).") \
    X(SkinNickBinding, "Скин: привязка по нику (SA:MP)", "Skin: nick binding (SA:MP)") \
    X(SkinAlwaysSelectedForMe, "Скин: всегда использовать выбранный скин для меня", "Skin: always use selected skin for me") \
    X(SkinAlwaysSelectedHint, "Если включено: ваш ped использует скин, выбранный во вкладке Скины. Скин по нику все равно имеет приоритет, когда привязка по нику включена и имя совпадает. Работает даже при выключенной привязке по нику.", "If on: your ped uses the skin chosen in the Skins tab. Nick-bound skin still wins when nick binding is on and your name matches. Works even when nick binding is off.") \
    X(DebugLog, "Отладочный лог (OrcOutFit.log)", "Debug log (OrcOutFit.log)") \
    X(UiFeaturesDiagnosticsHeader, "Диагностика [Features]", "Diagnostics [Features]") \
    X(UiFeaturesDiagnosticsHint, "Действует сразу; OrcOutFit.ini пишется с задержкой (~0.45 с).", "Applies immediately; OrcOutFit.ini write is debounced (~0.45s).") \
    X(HeldWeaponTraceUi, "HeldWeaponTrace (лог в руке)", "HeldWeaponTrace (held weapon log)") \
    X(HeldPoseDebugUi, "HeldPoseDebug (чаще held-лог)", "HeldPoseDebug (more held logs)") \
    X(HeldWeaponStatusIntervalUi, "HeldWeaponStatusIntervalMs", "HeldWeaponStatusIntervalMs") \
    X(TraceLevelCombo0, "0 — выкл", "0 — off") \
    X(TraceLevelCombo1, "1", "1") \
    X(TraceLevelCombo2, "2", "2") \
    X(LogOff, "Выкл", "Off") \
    X(LogErrorsOnly, "Только ошибки", "Errors only") \
    X(LogInfoFull, "Информация (полный)", "Info (full)") \
    X(DataPathFormat, "Объекты: %s", "Objects: %s") \
    X(WeaponsPathFormat, "Оружие: %s", "Weapons: %s") \
    X(SkinsPathFormat, "Скины: %s", "Skins: %s") \
    X(ReloadIni, "Перезагрузить INI", "Reload INI") \
    X(RescanObjects, "Пересканировать объекты", "Rescan objects") \
    X(PedSkinEditingTarget, "Скин ped для редактирования (из ped.dat)", "Ped skin to edit (from ped.dat)") \
    X(MySkin, "Мой скин", "My skin") \
    X(NoPedModelsInCacheReconnect, "В кеше пока нет моделей ped (загрузите мир / переподключитесь).", "No ped models in cache yet (load game world / reconnect).") \
    X(NoPedModelsInCache, "В кеше пока нет моделей ped.", "No ped models in cache yet.") \
    X(WearThisSkin, "Надеть этот скин (локальный игрок)", "Wear this skin (local player)") \
    X(Weapon, "Оружие", "Weapon") \
    X(WeaponSlotId, "Слот / ID оружия", "Weapon slot / id") \
    X(EditSecondWeapon, "Редактировать второе оружие (dual wield)", "Edit second weapon (dual wield)") \
    X(WeaponEditorUnavailable, "Редактор оружия недоступен.", "Weapon editor is not available.") \
    X(ShowOnBody, "Показывать на теле", "Show on body") \
    X(Copy, "Копировать", "Copy") \
    X(Paste, "Вставить", "Paste") \
    X(Bone, "Кость", "Bone") \
    X(OffsetX, "Смещение X", "Offset X") \
    X(OffsetY, "Смещение Y", "Offset Y") \
    X(OffsetZ, "Смещение Z", "Offset Z") \
    X(RotationX, "Поворот X (град)", "Rotation X (deg)") \
    X(RotationY, "Поворот Y (град)", "Rotation Y (deg)") \
    X(RotationZ, "Поворот Z (град)", "Rotation Z (deg)") \
    X(Scale, "Масштаб", "Scale") \
    X(ScaleXyz, "Масштаб X/Y/Z", "Scale X/Y/Z") \
    X(SaveToGlobal, "Записать глобальные позы на теле", "Write global body poses") \
    X(PerSkinPresetDisabledForCj, "Пресет скина: отключен только для CJ в одиночной игре. Используйте SA:MP или кнопку Надеть этот скин, чтобы сменить модель.", "Per-skin preset: disabled for single-player CJ only. Use SA:MP or Wear this skin to change model.") \
    X(SaveToSkinWeapons, "Записать позы в пресет скина", "Write poses to skin preset") \
    X(ToggleCommandAndKeyFormat, "Меню: %s | %s", "Toggle: %s | %s") \
    X(ToggleChatFormat, "Меню (чат): %s", "Toggle (chat): %s") \
    X(ToggleKeyFormat, "Клавиша меню: %s", "Toggle key: %s") \
    X(UnsupportedSampSpMode, "Сборка SA:MP не поддерживается - режим SP.", "SA:MP build unsupported - SP mode.") \
    X(NoDffObjectsFolder, "В папке Objects нет *.dff.", "No *.dff in Objects folder.") \
    X(Rescan, "Пересканировать", "Rescan") \
    X(Object, "Объект", "Object") \
    X(StandardObjectModelId, "ID стандартного объекта", "Standard object ID") \
    X(AddStandardObject, "Добавить в список на рендер", "Add to render list") \
    X(RemoveFromList, "Удалить из списка", "Remove from list") \
    X(StandardObjectListEmpty, "Список стандартных объектов пуст.", "Standard object list is empty.") \
    X(InvalidStandardObjectModel, "ID не найден или не является объектной моделью.", "ID was not found or is not an object model.") \
    X(SaveStandardObjectSkinSection, "Записать настройки объекта для скина", "Write object settings for this skin") \
    X(PedSkinDffName, "Скин ped (имя DFF)", "Ped skin (DFF name)") \
    X(Show, "Показывать", "Show") \
    X(SaveSkinSectionToObjectIni, "Записать настройки скина в INI объекта", "Write skin settings to the object INI") \
    X(RescanObjectsFolder, "Пересканировать папку Objects", "Rescan Objects folder") \
    X(CustomSkinsHint, "Кастомные скины - DFF/TXD в папке Skins.", "Custom skins - DFF/TXD in Skins folder.") \
    X(StandardSkinsHint, "Стандартная замена сохраняет ID модели ped. Кнопка «Надеть этот скин» меняет ID локального игрока.", "Standard replacement keeps the ped model ID. 'Wear this skin' changes the local player model ID.") \
    X(RandomSkinsHint, "Пулы берутся из OrcOutFit\\Skins\\Random\\<dff>\\*.dff. Имя папки должно совпадать с базовым DFF из списка стандартных скинов.", "Pools are read from OrcOutFit\\Skins\\Random\\<dff>\\*.dff. The folder name must match the base DFF in the standard skin list.") \
    X(EnableRandomSkins, "Включить рандомные скины", "Enable random skins") \
    X(SkinRandomIncludeVanilla, "Добавлять стандартный скин в random-пул", "Include vanilla skin in random pools") \
    X(SkinRandomIncludeVanillaHint, "При random-выборе одним вариантом может быть исходный ped без кастомного DFF.", "When random picks a skin, one outcome can be the original ped without a custom DFF.") \
    X(RandomSkinPoolsFormat, "Пулов: %d, вариантов: %d", "Pools: %d, variants: %d") \
    X(RandomSkinPoolRowFormat, "%s: %d вариант(ов)", "%s: %d variant(s)") \
    X(RandomPickMode, "Режим выбора", "Pick mode") \
    X(RandomPickModeRandom, "Случайный", "Random") \
    X(RandomPickModeSequential, "Последовательный", "Sequential") \
    X(RandomPickModeNoRepeat, "Случайный без повтора", "Random no repeat") \
    X(SelectedSkinSource, "Тип выбранного скина", "Selected skin type") \
    X(SelectedCustomSkin, "Кастомный скин", "Custom skin") \
    X(SelectedStandardSkin, "Стандартный скин", "Standard skin") \
    X(SkinSearch, "Поиск", "Search") \
    X(SkinSearchCustomHint, "часть имени DFF", "DFF name part") \
    X(SkinSearchStandardHint, "DFF или ID", "DFF or ID") \
    X(SelectedSkinFormat, "Выбран: %s", "Selected: %s") \
    X(ShowSelectedSkin, "Показать выбранный", "Show selected") \
    X(SavedSkinMissingFormat, "Сохранённый скин не найден: %s", "Saved skin not found: %s") \
    X(SavedStandardSkinMissingFormat, "Сохранённый стандартный скин не найден: ID %d", "Saved standard skin not found: ID %d") \
    X(NoSkinsMatchSearch, "По фильтру ничего не найдено.", "No skins match the filter.") \
    X(NoDffSkinsFolder, "В папке Skins нет *.dff.", "No *.dff in Skins folder.") \
    X(Skin, "Скин", "Skin") \
    X(BindSkinToNicks, "Привязать этот скин к никам", "Bind this skin to nick(s)") \
    X(NicksCommaSeparated, "Ники (через запятую).", "Nicks (comma-separated).") \
    X(NickPlaceholder, "Nick1,Nick2", "Nick1,Nick2") \
    X(SaveSkinIni, "Записать привязку скина по нику", "Write skin nickname binding") \
    X(ReloadStandardSkinBindings, "Перечитать привязки скинов", "Reload skin bindings") \
    X(StandardSkinBindingsLoadedFormat, "Прочитано записей из StandardSkins.ini: %d", "Entries read from StandardSkins.ini: %d") \
    X(StandardSkinBindingsMissing, "StandardSkins.ini отсутствует. Привязок нет.", "StandardSkins.ini is missing. There are no bindings.") \
    X(StandardSkinBindingsReloadFailed, "Ошибка чтения StandardSkins.ini. Привязки сохранены в памяти.", "Could not read StandardSkins.ini. The current bindings remain active.") \
    X(RescanRandomSkinPools, "Пересканировать рандомные пулы", "Rescan random skin pools") \
    X(RandomSkinPoolsRescanned, "Пулы обновлены. Варианты применяются при создании педа или смене его модели.", "Pools updated. Variants are applied when a ped spawns or changes model.") \
    X(RandomSkinPoolsRescanFailed, "Ошибка чтения папки Skins\\Random. Пулы сохранены в памяти.", "Could not read Skins\\Random. The current pools remain active.") \
    X(CustomSkinsRescanned, "Список скинов обновлён.", "Skin list updated.") \
    X(CustomSkinsRescanFailed, "Часть данных скинов не прочитана. Подробности в OrcOutFit.log.", "Some skin data could not be read. See OrcOutFit.log for details.") \
    X(RescanSkins, "Пересканировать скины", "Rescan skins") \
    X(WeaponReplacementHint, "Замена применяется к оружию OrcOutFit на теле и к видимому оружию в руках. По нику: Weapons\\GunsNick\\<weapon>_<nick>.dff. Случайно по типу оружия: Weapons\\Guns\\<weapon>\\*.dff. Случайно по скину: Weapons\\Guns\\<weapon>\\<skin>\\*.dff.", "Replacement applies to OrcOutFit body weapons and visible weapons in hands. By nick: Weapons\\GunsNick\\<weapon>_<nick>.dff. Random by weapon type: Weapons\\Guns\\<weapon>\\*.dff. Random by skin: Weapons\\Guns\\<weapon>\\<skin>\\*.dff.") \
    X(EnableWeaponReplacement, "Включить замену оружия", "Enable weapon replacement") \
    X(ReplaceWeaponsOnBody, "Заменять оружие на теле", "Replace weapons on body") \
    X(ReplaceWeaponsInHands, "Заменять оружие в руках", "Replace weapons in hands") \
    X(WeaponHudIconFromGunsTxd, "HUD: иконка оружия из Guns/замены (`<оружие>icon`)", "HUD: weapon icon from Guns/replacement (`<weapon>icon`)") \
    X(WeaponHudIconFromGunsTxdHint, "Только локальный игрок. В TXD Guns логично называть иконку «папка_типа + icon» — например desert_eagleicon в любом файле под Weapons\\Guns\\desert_eagle\\ (в т.ч. malorianarms3516.txd), без привязки к basename варианта. Если в weapon.dat/Ide худ запрашивает другое имя (например colt45icon), плагин делает ремап на вашу текстуру.", "Local player only. In Guns TXDs, name the HUD icon as the Guns weapon-folder name plus icon — e.g. desert_eagleicon inside any file under Weapons\\Guns\\desert_eagle\\ (including malorianarms3516.txd), regardless of variant basename. If weapon.dat/Ide requests another sprite name (e.g. colt45icon), the plugin remaps to your desert_eagleicon.") \
    X(WeaponReplacementRandomIncludeVanilla, "Добавлять штатное оружие в пул Guns random", "Include vanilla weapon in Guns random pools") \
    X(WeaponReplacementRandomIncludeVanillaHint, "При выборе random из Guns вариантом может оказаться обычная модель игры (без замены по DFF).", "When random picks from Guns, one outcome can be the stock game weapon (no DFF replacement).") \
    X(WeaponReplacementStatsFormat, "Guns: %d общий random, %d по скину. GunsNick: %d.", "Guns: %d weapon-random, %d skin-random. GunsNick: %d.") \
    X(RescanWeaponReplacement, "Пересканировать замену оружия", "Rescan weapon replacement") \
    X(WeaponReplacementRescanned, "Список моделей оружия обновлён.", "Weapon models updated.") \
    X(WeaponAssetRescanFailed, "Ошибка чтения Guns или GunsNick. Текущие ресурсы сохранены.", "Could not read Guns or GunsNick. The current assets remain active.") \
    X(EnableWeaponTextures, "Включить текстуры оружия", "Enable weapon textures") \
    X(WeaponTextureNickBinding, "Текстуры оружия по нику (SA:MP)", "Weapon textures by nick (SA:MP)") \
    X(WeaponTextureRandomMode, "Рандомные текстуры оружия", "Random weapon textures") \
    X(WeaponTextureStandardRemap, "Варианты *_remap из TXD модели оружия", "Use *_remap variants from the game's weapon TXD") \
    X(WeaponTextureStandardRemapHint, "Как у скинов: в TXD загруженной модели ищутся пары base + base*_remap*; вариант случайно закрепляется за ped. Подмена идёт до кастомного TXD из Guns.", "PedFuncs-style: scanned from the streamed weapon model dictionary; one random variant sticks per ped before any custom TXD overlay from Guns.") \
    X(WeaponTextureHint, "Кастомные TXD (имена текстур как в материалах меша оружия): ник Weapons\\GunsNick\\<weapon>_<nick>.txd; по скину Weapons\\Guns\\<weapon>\\<dff>.txd; запасной общий словарь Weapons\\Guns\\<weapon>\\<weapon>.txd если нет своего <dff>.txd; random Weapons\\Guns\\<weapon>\\<dff>\\*.txd. Замена геометрии отдельно (DFF). *_remap в TXD при первой загрузке.", "Custom TXDs (names match weapon materials): nick Weapons\\GunsNick\\<weapon>_<nick>.txd; skin Weapons\\Guns\\<weapon>\\<dff>.txd; fallback bundle Weapons\\Guns\\<weapon>\\<weapon>.txd when no per-skin file; random Weapons\\Guns\\<weapon>\\<dff>\\*.txd. Mesh = DFF replacement. *_remap parsed on TXD load.") \
    X(WeaponTextureStatsRemapNote, "`*_remap` в Guns/GunsNick TXD не отдельные файлы: число слотов см. только после загрузки TXD (лог lvl 2), не в этой строке.", "`*_remap` inside Guns/GunsNick TXDs are not separate indexed files — slot counts appear only after TXD load (lvl 2 log), not in this stats line.") \
    X(WeaponTextureStatsFormat, "TXD в индексе: %d; по скину (корень папки): %d; random-пулов: %d; по нику: %d.", "Indexed .txd files: %d; skin binding (weapon root): %d; random pool entries: %d; nick: %d.") \
    X(RescanWeaponTextures, "Пересканировать текстуры оружия", "Rescan weapon textures") \
    X(WeaponTexturesRescanned, "Список текстур оружия обновлён.", "Weapon textures updated.") \
    X(EnableTextureRemaps, "Включить замену текстур (*_remap)", "Enable texture remaps (*_remap)") \
    X(UnsupportedSampTextureNickBinding, "Неподдерживаемая сборка SA:MP - привязка текстур по нику неактивна.", "Unsupported SA:MP build - texture nick binding inactive.") \
    X(TextureNickBinding, "Привязка текстур по нику (SA:MP)", "Texture nick binding (SA:MP)") \
    X(TextureAutoNickBinding, "Авто-текстуры по нику (original_nick)", "Auto textures by nickname (original_nick)") \
    X(RandomMode, "Случайный режим", "Random mode") \
    X(RandomModePerTexture, "По каждой текстуре", "Per texture") \
    X(RandomModeLinkedVariant, "Связанный вариант", "Linked variant") \
    X(TextureRemapHint, "Remap в стиле PedFuncs работает на стандартных ped TXD, загруженных игрой.", "PedFuncs-style remap works on standard ped TXDs loaded by the game.") \
    X(NoLocalPedYet, "Локальный ped пока не найден.", "No local ped yet.") \
    X(LocalPedFormat, "Локальный ped: %s [%d]", "Local ped: %s [%d]") \
    X(TxdSlotFormat, "TXD слот: %d", "TXD slot: %d") \
    X(RandomizeLocal, "Случайные текстуры", "Randomize local") \
    X(OriginalTextures, "Вернуть оригинальные текстуры", "Original textures") \
    X(NoRemapTexturesFound, "В загруженном TXD нет текстур *_remap.", "No *_remap textures found in the loaded TXD.") \
    X(Original, "Оригинал", "Original") \
    X(NickBinding, "Привязка по нику", "Nick binding") \
    X(SaveCurrentTextureBinding, "Записать текстуры для ников", "Write textures for nicknames") \
    X(ReloadTextureBindings, "Обновить привязки", "Reload bindings") \
    X(TextureNickBindingsCountFormat, "Привязок по никам для этого ped: %d", "Nick bindings for this ped: %d") \
    X(TextureBindingRowFormat, "#%d: %s (%d слот(ов))", "#%d: %s (%d slot(s))") \
    X(Delete, "Удалить", "Delete") \
    X(KnownRemapPedModelsFormat, "Известных ped-моделей с remap: %d", "Known remap ped models: %d") \
    X(TextureStatsFormat, "%s [%d]: %d текстур, %d слот(ов)", "%s [%d]: %d texture(s), %d slot(s)") \
    X(WeaponsPresetLoading, "Загрузка пресета оружия…", "Loading weapon preset…")

enum class OrcUiLanguage {
    Russian = 0,
    English,
};

enum class OrcTextId {
#define ORC_UI_TEXT_ENUM(id, ru, en) id,
    ORC_UI_TEXTS(ORC_UI_TEXT_ENUM)
#undef ORC_UI_TEXT_ENUM
    Count,
};

extern OrcUiLanguage g_orcUiLanguage;

OrcUiLanguage OrcParseLanguage(const char* value);
const char* OrcLanguageId(OrcUiLanguage language);
const char* OrcLanguageDisplayName(OrcUiLanguage language);
const char* OrcText(OrcTextId id);
std::string OrcFormat(OrcTextId id, ...);
