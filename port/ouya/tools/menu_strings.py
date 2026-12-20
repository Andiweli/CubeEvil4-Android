# port/ouya/tools/menu_strings.py REPO (the repository root): run after the main app's menu texts change.
# Copies the OUYA menu's texts from the main app's in-game menu (all its languages) and adds the
# OUYA's own (all the main app's languages; English is Android's fallback).
import os, re, sys
repo = sys.argv[1]
src = os.path.join(repo, 'port/android-decomp/app/src/main/res')
dst = os.path.join(repo, 'port/ouya/app/src/main/res')
keys = ['ingame_title', 'ingame_back', 'ingame_graphics', 'ingame_resolution', 'ingame_on', 'ingame_off',
        'ingame_toggle_value', 'ingame_potato', 'ingame_potato_weather', 'ingame_potato_special',
        'ingame_potato_help', 'ingame_comfort', 'ingame_auto_aim', 'ingame_always_run', 'ingame_far_camera',
        'ingame_auto_aim_help', 'ingame_always_run_help', 'ingame_far_camera_help', 'ingame_perf_section',
        # master 0.99.15 (merged 14.11.2026): the particle effects and shadows of the Potato mode, the frame
        # skip Off / Normal / Aggressive (Aggressive: the game's own, runtime/cpu_skip.cpp)
        'ingame_potato_particles', 'ingame_particles_normal', 'ingame_particles_less', 'ingame_particles_none',
        'ingame_potato_shadows', 'ingame_frame_skip', 'ingame_skip_normal', 'ingame_skip_aggressive',
        'ingame_skip_normal_help', 'ingame_skip_aggressive_help', 'ingame_gentle_qte',
        # the cheats (wish of the project owner, 07.11.2026: the basic ones and the weapons, not the
        # characters and the extra games)
        'ingame_cheat_section_player', 'ingame_cheat_section_weapons',
        'ingame_cheat_health', 'ingame_cheat_ammo', 'ingame_cheat_invisible', 'ingame_cheat_onehit',
        'ingame_cheat_case', 'ingame_cheat_money', 'ingame_cheat_handcannon', 'ingame_cheat_killer7',
        'ingame_cheat_matilda', 'ingame_cheat_chicago', 'ingame_cheat_mine', 'ingame_cheat_rocket', 'ingame_cheat_qte',
        'ingame_cheats_help', 'ingame_cheat_done', 'ingame_cheat_already', 'ingame_cheat_raised',
        'ingame_cheat_not_now', 'ingame_cheat_no_room', 'ingame_cheat_queued', 'ingame_cheat_unsupported',
        # the disc installer again (OuyaInstaller)
        'ingame_discs', 'ingame_discs_help', 'ingame_import_discs',
        # wish of the project owner, 14.11.2026: the instant save, "Random items" and "Unlock extra games", the
        # section MANAGEMENT (export, import, delete the player data) and SOURCE, as in the main app
        'ingame_instant', 'ingame_slot', 'ingame_slot_details', 'ingame_slot_date', 'ingame_instant_save',
        'ingame_instant_load', 'ingame_instant_checking', 'ingame_instant_working', 'ingame_instant_ready',
        'ingame_instant_empty', 'ingame_instant_unavailable', 'ingame_instant_no_save', 'ingame_instant_unsupported',
        'ingame_instant_damaged', 'ingame_instant_failed', 'ingame_instant_saved', 'ingame_instant_overwrite_title',
        'ingame_instant_load_title', 'ingame_instant_overwrite', 'ingame_instant_load_warning', 'ingame_replace',
        'ingame_cheat_extras',
        # 1.0.0 (wish of the project owner, 17.11.2026): steady aim and the costumes
        'ingame_cheat_steady', 'ingame_cheat_costume', 'ingame_cheat_costume_normal', 'ingame_cheat_costume_jacket',
        'ingame_cheat_costume_special',
        # invert vertical, the performance cores, the keyboard and mouse heading (1.0.0)
        'ingame_aim_invert_v', 'ingame_perf_cores', 'ingame_perf_help', 'ingame_map_keyboard',
        # 1.1.0 (the project owner, 22.11.2026: groups 1-3): skip intro, Ashley's catch-up, stack and refill ammo,
        # reload without aiming
        'ingame_skip_intro', 'ingame_skip_intro_help', 'ingame_ashley_hold_help', 'ingame_cheat_stack',
        'ingame_cheat_stack_help', 'ingame_stack_standard', 'ingame_cheat_refill', 'ingame_cheat_refill_full',
        'ingame_cheat_refill_help', 'ingame_quick_reload', 'ingame_quick_reload_help',
        # the side labels of the menu (the project owner, 22.11.2026; the main app's 1.1.0 menu)
        'ingame_effects', 'ingame_side_control_type', 'ingame_side_assists', 'ingame_side_profile', 'ingame_side_unlocks',
        # 1.2.0-OUYA (the project owner, 29.11.2026; the main app's 1.1.3 to 1.1.7): the pages, rapid fire, the cheats
        # bloody mode and the merchant's, the quick weapon switch, the minimap with its treasures and items
        'ingame_settings', 'ingame_return', 'ingame_display', 'ingame_performance', 'ingame_controls_page',
        'ingame_rapid_fire', 'ingame_rapid_fire_help', 'ingame_cheat_bloody', 'ingame_cheat_bloody_help',
        'ingame_cheat_merchant_weapons', 'ingame_cheat_merchant_tunes', 'ingame_cheat_merchant_help',
        'ingame_side_merchant', 'ingame_side_stacking', 'ingame_cheat_section_world', 'ingame_quick_weapon',
        'ingame_minimap', 'ingame_minimap_pickups', 'ingame_minimap_pickups_hidden',
        'ingame_minimap_pickups_help', 'ingame_side_features',
        # 1.2.5-OUYA (the project owner, 03.12.2026; the main app's 1.1.8 to 1.2.4): the AUDIO page, knife parry, rapid
        # fire's steps, neck break, "Into the case" and "Health", aim sight, aim curve
        'ingame_audio', 'ingame_audio_summary', 'ingame_volume', 'ingame_side_levels', 'ingame_music_volume',
        'ingame_effects_volume', 'ingame_side_mute', 'ingame_volume_help', 'ingame_knife_parry', 'ingame_knife_parry_help',
        'ingame_rapid_firearms', 'ingame_rapid_knife', 'ingame_rapid_both', 'ingame_cheat_neck_break',
        'ingame_cheat_neck_break_help', 'ingame_side_into_case', 'ingame_cheat_pick_weapon', 'ingame_cheat_pick_special',
        'ingame_cheat_pick_upgrade', 'ingame_cheat_pick_grenade', 'ingame_cheat_pick_herb', 'ingame_side_health',
        'ingame_item_first_aid_spray', 'ingame_item_handgun', 'ingame_item_punisher', 'ingame_item_tmp', 'ingame_item_red9',
        'ingame_item_blacktail', 'ingame_item_shotgun', 'ingame_item_rifle', 'ingame_item_riot_gun', 'ingame_item_striker',
        'ingame_item_rifle_semi', 'ingame_item_broken_butterfly', 'ingame_item_infinite_launcher', 'ingame_item_silencer',
        'ingame_item_stock_red9', 'ingame_item_stock_tmp', 'ingame_item_scope_rifle', 'ingame_item_scope_semi',
        'ingame_item_scope_infrared', 'ingame_item_scope_mine', 'ingame_item_flash_grenade', 'ingame_item_incendiary',
        'ingame_item_hand_grenade', 'ingame_item_green_herb', 'ingame_item_red_herb', 'ingame_item_yellow_herb',
        'ingame_aim_sight', 'ingame_aim_sight_beam', 'ingame_aim_sight_dot', 'ingame_aim_sight_cross',
        'ingame_aim_sight_help', 'ingame_aim_curve', 'ingame_aim_curve_help',
        # 1.3.7-OUYA: the side label of "Reload with L1"
        'ingame_map_controller',
        'ingame_cheat_extras_text', 'ingame_cheat_extras_later', 'ingame_cheat_extras_already',
        'ingame_language_restart_title', 'ingame_restart', 'ingame_later',
        # 1.3.5-OUYA: the app icon's question (MANAGEMENT -> App icon)
        'ingame_cancel',
        'ingame_management', 'ingame_card_busy', 'ingame_card_none', 'ingame_export', 'ingame_export_zip',
        'ingame_import', 'ingame_wipe', 'ingame_wipe_cancel', 'ingame_wipe_yes', 'ingame_exported', 'ingame_imported',
        'ingame_import_no_space', 'ingame_import_busy', 'ingame_import_no_card', 'ingame_import_bad',
        'ingame_import_exists', 'ingame_source', 'ingame_source_line',
        # RetroTouch (wish of the project owner, 15.11.2026): the main app's touch settings
        'ingame_touch_controls', 'ingame_touch_auto', 'ingame_touch_force', 'ingame_touch_suppress',
        'ingame_button_style', 'ingame_button_icons', 'ingame_button_labels', 'ingame_button_style_help',
        'ingame_touch_help', 'ingame_latch', 'ingame_latch_b', 'ingame_latch_help',
        # the game's language with the European discs (15.11.2026)
        'ingame_game_language', 'ingame_language_device', 'ingame_language_help', 'ingame_language_restart_text',
        # the update button (15.11.2026)
        'ingame_update', 'ingame_up_to_date', 'ingame_update_page']
Q = "\\'"  # an apostrophe in an Android string
own = {
    'values': {
        # the menu's cheats: the main app's heading says "& Mods", the OUYA has no mods
        'ouya_cheats': 'Cheats',
        'ouya_view_distance': 'View distance',
        'ouya_colours': 'Colour calculation',
        'ouya_colours_simple': 'Simplified',
        'ouya_colours_exact': 'Exact',
        'ouya_graphics_help': 'Resolution: the game' + Q + 's picture as a share of the GameCube' + Q + 's 640 × 528 '
                              'points; lower is faster. The simplified colour calculation saves graphics work; colours '
                              'may differ very slightly. View distance: how far you see before the distance fog; what '
                              'lies behind it is not drawn. It takes effect at once.',
    },
    'values-de': {
        'ouya_cheats': 'Cheats',
        'ouya_view_distance': 'Sichtweite',
        'ouya_colours': 'Farbberechnung',
        'ouya_colours_simple': 'Vereinfacht',
        'ouya_colours_exact': 'Genau',
        'ouya_graphics_help': 'Auflösung: das Bild des Spiels als Anteil der 640 × 528 Punkte des GameCube; weniger ist '
                              'schneller. Die vereinfachte Farbberechnung spart Grafikarbeit; Farben können ganz leicht '
                              'abweichen. Sichtweite: wie weit du bis zum Distanznebel siehst; was dahinter liegt, wird '
                              'nicht gezeichnet. Sie wirkt sofort.',
    },
    # the other languages of the main app's menu (08.11.2026, wish of the project owner); its words for fog,
    # doors and cut scenes; no form of address, the main app mixes them
    'values-fr': {
        'ouya_cheats': 'Triches',
        'ouya_view_distance': 'Distance de vue',
        'ouya_colours': 'Calcul des couleurs',
        'ouya_colours_simple': 'Simplifié',
        'ouya_colours_exact': 'Exact',
        'ouya_graphics_help': 'Résolution : l’image du jeu en proportion des 640 × 528 points de la GameCube ; plus '
                              'bas, c’est plus rapide. Le calcul simplifié des couleurs allège le travail graphique ; '
                              'les couleurs peuvent différer très légèrement. Distance de vue : jusqu’où porte la vue '
                              'avant le brouillard lointain ; ce qui se trouve au-delà n’est pas dessiné. Elle '
                              's’applique aussitôt.',
    },
    'values-es': {
        'ouya_cheats': 'Trucos',
        'ouya_view_distance': 'Distancia de visión',
        'ouya_colours': 'Cálculo de colores',
        'ouya_colours_simple': 'Simplificado',
        'ouya_colours_exact': 'Exacto',
        'ouya_graphics_help': 'Resolución: la imagen del juego como parte de los 640 × 528 puntos de la GameCube; '
                              'menos es más rápido. El cálculo de colores simplificado ahorra trabajo gráfico; los '
                              'colores pueden variar muy ligeramente. Distancia de visión: hasta dónde llega la vista '
                              'antes de la niebla lejana; lo que queda detrás no se dibuja. Se aplica '
                              'al instante.',
    },
    'values-it': {
        'ouya_cheats': 'Trucchi',
        'ouya_view_distance': 'Distanza visiva',
        'ouya_colours': 'Calcolo dei colori',
        'ouya_colours_simple': 'Semplificato',
        'ouya_colours_exact': 'Esatto',
        'ouya_graphics_help': 'Risoluzione: l’immagine del gioco come quota dei 640 × 528 punti del GameCube; meno è '
                              'più veloce. Il calcolo semplificato dei colori riduce il lavoro grafico; i colori possono '
                              'differire leggermente. Distanza visiva: fin dove arriva la vista prima della nebbia in '
                              'lontananza; ciò che sta oltre non viene disegnato. Vale '
                              'subito.',
    },
    'values-pt': {
        'ouya_cheats': 'Trapaças',
        'ouya_view_distance': 'Distância de visão',
        'ouya_colours': 'Cálculo de cores',
        'ouya_colours_simple': 'Simplificado',
        'ouya_colours_exact': 'Exato',
        'ouya_graphics_help': 'Resolução: a imagem do jogo como fração dos 640 × 528 pontos do GameCube; menos é mais '
                              'rápido. O cálculo de cores simplificado poupa trabalho gráfico; as cores podem variar '
                              'muito pouco. Distância de visão: até onde a vista alcança antes da neblina distante; o '
                              'que fica além não é desenhado. Vale de imediato.',
    },
    'values-ru': {
        'ouya_cheats': 'Читы',
        'ouya_view_distance': 'Дальность обзора',
        'ouya_colours': 'Расчёт цветов',
        'ouya_colours_simple': 'Упрощённый',
        'ouya_colours_exact': 'Точный',
        'ouya_graphics_help': 'Разрешение: изображение игры как доля от 640 × 528 точек GameCube; меньше — быстрее. '
                              'Упрощённый расчёт цветов снижает нагрузку на графику; цвета могут совсем немного '
                              'отличаться. Дальность обзора: как далеко видно до дальнего тумана; то, что за ним, не '
                              'рисуется. Действует сразу.',
    },
    'values-ar': {
        'ouya_cheats': 'الغش',
        'ouya_view_distance': 'مدى الرؤية',
        'ouya_colours': 'حساب الألوان',
        'ouya_colours_simple': 'مبسّط',
        'ouya_colours_exact': 'دقيق',
        'ouya_graphics_help': 'الدقة: صورة اللعبة كنسبة من 640&#x200E; × &#x200E;528 نقطة في GameCube؛ الأقل أسرع. '
                              'يخفف حساب الألوان المبسّط عبء الرسوميات؛ وقد تختلف الألوان اختلافًا طفيفًا جدًا. مدى '
                              'الرؤية: إلى أي مدى تمتد الرؤية قبل ضباب المسافة؛ وما يقع خلفه لا يُرسم. يسري '
                              'فورًا.',
    },
    'values-hi': {
        'ouya_cheats': 'चीट्स',
        'ouya_view_distance': 'दृश्य दूरी',
        'ouya_colours': 'रंग गणना',
        'ouya_colours_simple': 'सरलीकृत',
        'ouya_colours_exact': 'सटीक',
        'ouya_graphics_help': 'रिज़ॉल्यूशन: GameCube के 640 × 528 बिंदुओं के हिस्से के रूप में गेम की तस्वीर; कम होने '
                              'पर तेज़। सरलीकृत रंग गणना ग्राफ़िक्स का काम कम करती है; रंग बहुत थोड़े अलग हो सकते '
                              'हैं। दृश्य दूरी: दूरी के कोहरे से पहले कितनी दूर तक दिखता है; उसके पीछे का हिस्सा नहीं '
                              'बनाया जाता। यह तुरंत लागू होती है।',
    },
    'values-in': {
        'ouya_cheats': 'Cheat',
        'ouya_view_distance': 'Jarak pandang',
        'ouya_colours': 'Perhitungan warna',
        'ouya_colours_simple': 'Disederhanakan',
        'ouya_colours_exact': 'Tepat',
        'ouya_graphics_help': 'Resolusi: gambar game sebagai bagian dari 640 × 528 titik GameCube; lebih rendah lebih '
                              'cepat. Perhitungan warna yang disederhanakan mengurangi beban grafis; warna bisa sedikit '
                              'sekali berbeda. Jarak pandang: seberapa jauh pandangan sampai kabut jarak jauh; yang ada '
                              'di baliknya tidak digambar. Langsung berlaku.',
    },
    'values-zh': {
        'ouya_cheats': '作弊',
        'ouya_view_distance': '视距',
        'ouya_colours': '颜色计算',
        'ouya_colours_simple': '简化',
        'ouya_colours_exact': '精确',
        'ouya_graphics_help': '分辨率：游戏画面占 GameCube 640 × 528 像素点的比例；越低越快。简化的颜色计算可减轻图形'
                              '负担；颜色可能有极细微的差别。视距：在远处雾气之前能看多远；雾气后面的内容不会绘制。'
                              '立即生效。',
    },
}
# MANAGEMENT's own texts (menu_strings_management.json, 14.11.2026)
import json
management = json.load(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'menu_strings_management.json'),
                            encoding='utf-8'))
management.pop('_comment', None)
for d in sorted(os.listdir(src)):
    f = os.path.join(src, d, 'strings_ingame.xml')
    if not d.startswith('values') or not os.path.isfile(f):
        continue
    text = open(f, encoding='utf-8').read()
    lines = []
    for k in keys:
        # a string or a plural (ingame_exported)
        m = re.search(r'^\s*<(string|plurals) name="%s"[^>]*>.*?</\1>' % k, text, re.M | re.S)
        if m:
            line = m.group(0).strip()
            if k == 'ingame_title':
                # the OUYA app's name (decision of the project owner, 14.11.2026)
                line = line.replace('CubeEvil4', 'CubeEvil4 Potato')
            lines.append('    ' + line)
        elif d == 'values':
            sys.exit('missing ' + k)
    for k, v in own.get(d, {}).items():
        lines.append('    <string name="%s">%s</string>' % (k, v))
    for k, v in management.get(d, {}).items():
        # (1.2.0-OUYA: the pages' summaries) a plain "&" as XML wants it
        v = re.sub(r'&(?!(?:[a-zA-Z]+|#[0-9]+|#x[0-9a-fA-F]+);)', '&amp;', v)
        lines.append('    <string name="%s">%s</string>' % (k, v))
    # "Gentler QTEs": the main app's help without its second sentence (a finger on the touch screen)
    m = re.search(r'<string name="ingame_gentle_qte_help">(.*?)</string>', text, re.S)
    if m:
        first = re.match(r'(.*?(?:[.।](?=\s|$)|。))', m.group(1), re.S)
        lines.append('    <string name="ouya_gentle_qte_help">%s</string>' % (first.group(1) if first else m.group(1)))
    elif d == 'values':
        sys.exit('missing ingame_gentle_qte_help')
    os.makedirs(os.path.join(dst, d), exist_ok=True)
    with open(os.path.join(dst, d, 'strings_menu.xml'), 'w', encoding='utf-8', newline='\n') as out:
        out.write('<?xml version="1.0" encoding="utf-8"?>\n')
        out.write('<!-- The OUYA app menu (L3): the texts of the main app\'s in-game menu\n'
                  '     (port/android-decomp/app/src/main/res/values*/strings_ingame.xml, copied with their\n'
                  '     translations by a script) and the OUYA\'s own (port/ouya/tools/menu_strings.py). -->\n<resources>\n')
        out.write('\n'.join(lines) + '\n</resources>\n')
    print(d, len(lines))
