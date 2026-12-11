"""Fabrique tests/settings/full.json : des reglages ou CHAQUE valeur differe de son defaut et ou
chaque liste est remplie. Point de depart : la sortie d'un aller-retour sur "{}" (les defauts,
tels que l'application les ecrit), passee en argument. A relancer quand un reglage s'ajoute :
une cle absente d'ici n'est pas couverte par settings_test.bat.
Usage : python tests/settings/make_full.py <defauts.json> <sortie.json>"""
import json, sys

d = json.load(open(sys.argv[1], encoding='utf-8'))
F = 'C:\\fc_fixture'           # chemins fictifs : les onglets charges ne listent rien de reel

# "lang" : 6 = neerlandais. Une langue EGALE a celle de Windows est volontairement oubliee au
# chargement (cf. apply_saved_lang) : il en faut une que la machine de test n'a pas.
# "startup" reste 0 (reprendre la session) : c'est la seule valeur qui relit l'arbre des
# panneaux, qu'on veut tester. Les bornes (alt_strength 100..800...) sont celles du chargement.
SAME_AS_DEFAULT = {'startup'}
scal = {
    'theme': 3, 'lang': 6, 'animations': 0, 'recents_track': 0, 'attach_existing': 0, 'sidebar_w': 300,
    'font_delta': 2, 'vsync': 0, 'recents_show': 0, 'recents_shown': 8, 'thumbs': 0,
    'fps_cap': 120, 'reverse_scroll': 1, 'alt_rows': 1, 'ui_web': 1, 'alt_strength': 300,
    'hover_underline': 1, 'overscroll': 1, 'miller_col_w': 260, 'dblclick_parent': 1,
    'video_autoplay': 1, 'shell_copy': 1, 'copy_verify': 1, 'video_muted': 1, 'video_volume': 40,
    'git_status': 0, 'show_checkboxes': 0, 'show_tooltips': 0, 'show_hidden': 1, 'show_system': 1,
    'show_ext': 0, 'row_spacing': 8, 'inactive_opacity': 80, 'round_corners': 0, 'cleartype': 1,
    'calc_sizes': 1, 'calc_ssd': 0, 'calc_hdd': 0, 'calc_net': 1, 'single_click': 1,
    'single_click_dirs': 1, 'hover_select': 1, 'grep_exclude': 5, 'grep_types': 7, 'grep_case': 1,
    'grep_word': 1, 'grep_scope': 2, 'grep_mask': '*.txt', 'grep_split': 600, 'grep_preview': 1, 'grep_max_mb': 16,
    'inspector_layout': 1, 'insp_sel_sort': 1, 'newtab_show': 1, 'breadcrumbs': 0,
    'font_name': 'Consolas', 'startup': 0, 'charkey': 1, 'compact_paths': 1, 'sidebar_follow': 1,
    'sys_scheme': 1, 'scheme_light': 2, 'scheme_dark': 3,
}
for k, v in scal.items():
    if k in d and d[k] == v and k not in SAME_AS_DEFAULT: raise SystemExit('%s : valeur egale au defaut' % k)
    d[k] = v
# Toute cle scalaire des defauts doit etre variee ici (sinon elle n'est pas testee).
oubli = [k for k, v in d.items() if isinstance(v, (int, str)) and k not in scal and k != 'focus']
if oubli: raise SystemExit('cles scalaires non variees : ' + ', '.join(oubli))

d['grep_history'] = ['alpha', 'beta gamma']
for c in d['columns']:
    if c['col'] in ('totalitems', 'datecreated'): c['visible'] = 1
    if c['col'] == 'type': c['visible'] = 0
d['columns'].insert(1, d['columns'].pop(d['columns'].index(next(c for c in d['columns'] if c['col'] == 'size'))))
cm = d['ctxmenu']
cm['more'].append(cm['menu'].pop(cm['menu'].index('compare')))
cm['hidden'].append('tgz')
cm['shell_hidden'].append('git_gui')
d['lockedviews'] = [{'path': F + '\\locked', 'sort_col': 2, 'sort_desc': 1, 'dir_order': 1,
                     'view_mode': 1, 'view_zoom': 30, 'group_date': 1, 'treemap': 0, 'miller': 0,
                     'scope': 1}]
d['defaultview'] = {'sort_col': 1, 'sort_desc': 1, 'dir_order': 2, 'view_mode': 0, 'view_zoom': 0,
                    'group_date': 0, 'treemap': 0, 'miller': 0}
d['labelcolors'] = [{'path': F + '\\rouge.txt', 'rgb': 0xE53935}]
d['collections'] = [{'id': 1, 'name': 'Vacances', 'rgb': 0x1E88E5,
                     'items': [F + '\\photo1.jpg', F + '\\photo2.jpg']}]
d['itemorders'] = [{'path': F + '\\range', 'names': ['zeta', 'alpha', 'mu']}]
# Seuls les raccourcis REMAPPES s'enregistrent (les defauts sont absents de "{}") : un remappage
# (Ctrl+Alt+U) et une commande DELIEE (vk 0) couvrent les deux cas.
d['shortcuts'] = [{'id': 'ui.theme', 'mods': 5, 'vk': 85}, {'id': 'tab.new', 'mods': 0, 'vk': 0}]
for m in d['mouse']:
    if m['gesture'] == 'TL': m['cmd'] = 'nav.up'
d['focus'] = F + '\\b'
d['layout'] = {'kind': 'split', 'dir': 1, 'ratio': 0.375,
               'a': {'kind': 'leaf', 'active': 1,
                     'tabs': [F + '\\a', {'dir': F + '\\a\\sous', 'name': 'Nomme', 'root': F + '\\a\\sous'}]},
               'b': {'kind': 'leaf', 'active': 0, 'tabs': [F + '\\b', '::ThisPC']}}
d['bookmarks'] = [{'path': F + '\\marque', 'thispc': False}, {'path': '::ThisPC', 'thispc': True}]
d['netlocations'] = [{'path': '\\\\fc-fixture-nas\\partage'}]
d['sidebar_tree'] = [F + '\\deplie']
d['recents'] = [F + '\\r1', F + '\\r2']
d['window'] = {'x': 10, 'y': 20, 'w': 900, 'h': 600, 'max': False}
json.dump(d, open(sys.argv[2], 'w', encoding='utf-8', newline='\n'), indent=2, ensure_ascii=False)
print('ecrit', sys.argv[2])
