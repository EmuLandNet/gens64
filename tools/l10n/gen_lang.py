#!/usr/bin/env python3
# gens-fltk: makes src/fltk/fltk_lang_ru.inc (the Russian texts of tr()) from docs/l10n/ru.csv
#   python3 tools/l10n/gen_lang.py            (from the root of the repository)
# ru.csv: Section, English, Russian, Note. A row "A / B / C" with as many parts in both languages gives
# each part; the texts of the code are found as they are written (with their line breaks): a Russian text
# gets line breaks like the English one. Reports the texts of the table not found in the code.
import csv, glob, os, re, sys
here = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, here)
import lit

root = os.path.abspath(os.path.join(here, '..', '..'))
src_dir = os.path.join(root, 'gens64', 'src', 'fltk')

def norm(s):
	return re.sub(r'\s+', ' ', s).strip()

T = {}
def put(en, ru):
	T[norm(en)] = ru

rows = list(csv.reader(open(os.path.join(root, 'docs', 'l10n', 'ru.csv'), encoding='utf-8')))[1:]
for sec, en, ru, note in rows:
	if not ru or ru.startswith('('):
		continue
	en, ru = en.replace('\\n', '\n'), ru.replace('\\n', '\n')	# "\n" in the table: a line break
	e, r = en.split(' / '), ru.split(' / ')
	if len(e) > 1 and len(e) == len(r) and not en.endswith('Enabled / Disabled') and ' + ' not in en:
		for a, b in zip(e, r):
			put(a, b)
	put(en, ru)	# also as a whole: "Game Genie / Patch" is one text

# the rows of the table that stand for several texts of the code
for i in range(10):
	put(f'Load State {i}', f'Загрузить слот {i}')
	put(f'Save State {i}', f'Сохранить в слот {i}')
	put(f'Set State {i}', f'Выбрать слот {i}')
for i in range(1, 17):
	put(f'Lua Custom Hotkey {i}', f'Клавиша Lua {i}')
for i in range(1, 4):
	put(f'Toggle Player Track {i}', f'Дорожка игрока {i}')
for i in range(5):
	put(f'Latency Compensation {i}', f'Компенсация задержки {i}')
put('Load Current Savestate', 'Загрузить текущий слот')
put('Load Current Savestate (key2)', 'Загрузить текущий слот (клавиша 2)')
put('Latency compensation: %d frame', 'Компенсация задержки: %d кадр')
put('Latency compensation: %d frames', 'Компенсация задержки: %d кадр(ов)')
put('Save Current Savestate', 'Сохранить в текущий слот')
put('Save Current Savestate (key2)', 'Сохранить в текущий слот (клавиша 2)')
put('Fullscreen Mode On/Off', 'Полный экран вкл./выкл.')
put('Fullscreen Mode On/Off (key 2)', 'Полный экран вкл./выкл. (клавиша 2)')
for p in ['1', '1-B', '1-C', '1-D', '2', '2-B', '2-C', '2-D']:
	put('Player ' + p, 'Игрок ' + p)
for c in ['Z80', 'YM2612', 'PSG', 'DAC']:
	put(c + ' Enabled', c + ' включён')
	put(c + ' Disabled', c + ' выключен')
for c in ['PCM', 'PWM']:
	put(c + ' Sound Enabled', 'Звук ' + c + ' включён')
	put(c + ' Sound Disabled', 'Звук ' + c + ' выключен')
put('CD Audio Enabled', 'Звук CD включён')
put('CD Audio Sound Disabled', 'Звук CD выключен')
for l, r in {'Scroll A': 'Слой A', 'Scroll B': 'Слой B', 'Sprites': 'Спрайты', '32X Plane': 'Плоскость 32X'}.items():
	put(l, r)
	put(l + ' Low', r + ': нижний')
	put(l + ' High', r + ': верхний')
	put(l + ' Swap Priority', r + ': смена приоритета')
put('32X Swap Priority', '32X: смена приоритета')
put('Sprites Always On Top', 'Спрайты всегда сверху')
put('Lock Palette', 'Заморозить палитру')
put('VSync', 'Верт. синхронизация')
put('Fast blur', 'Размытие')
put('Edit Watch', 'Изменить адрес')
put('Add Watch', 'Новый адрес')
put('Duplicate', 'Дублировать')
put('Yes', 'Да')
put('No', 'Нет')
put('Close', 'Закрыть')
put('Cancel', 'Отмена')
put('OK', 'OK')

def sentences(s):
	return [x for x in re.split(r'(?<=[.!?:])\s+', s) if x]

def wrap(text, width):
	out, line = [], ''
	for w in text.split(' '):
		if line and len(line) + 1 + len(w) > width:
			out.append(line)
			line = w
		else:
			line = line + ' ' + w if line else w
	out.append(line)
	return '\n'.join(out)

# the Russian text with line breaks like the English one of the code
def shape(en, ru):
	if '\n' not in en or '\n' in ru:	# the line breaks of the table as they are
		return ru
	paras = en.split('\n\n')
	width = max(len(l) for l in en.split('\n'))
	if len(paras) > 1:
		ss, out, k = sentences(ru), [], 0
		for i, p in enumerate(paras):
			n = len(sentences(p.replace('\n', ' ')))
			part = ss[k:] if i == len(paras) - 1 else ss[k:k + n]
			k += n
			if part:
				out.append(' '.join(part))
		return '\n\n'.join(wrap(p, width) for p in out)
	return wrap(ru, width)

found, entries = set(), {}
for f in sorted(glob.glob(os.path.join(src_dir, '*.cpp'))):
	for g in lit.groups(open(f, encoding='utf-8', errors='replace').read()):
		v = g['value']
		k = norm(v)
		if k in T:
			found.add(k)
			entries[v] = shape(v, T[k])
for k, ru in T.items():	# the parts of the menu paths and the like
	entries.setdefault(k, ru)

def c_str(s):
	return '"' + s.replace('\\', '\\\\').replace('"', '\\"').replace('\n', '\\n').replace('\t', '\\t') + '"'

with open(os.path.join(src_dir, 'fltk_lang_ru.inc'), 'w', encoding='utf-8', newline='\n') as o:
	o.write('// made by tools/l10n/gen_lang.py from docs/l10n/ru.csv: do not edit\n')
	for en in sorted(entries):
		if entries[en] != en:
			o.write('{ %s, %s },\n' % (c_str(en), c_str(entries[en])))
print('%d texts, %d of the table found in the code as they are' % (len(entries), len(found)))
if '-v' in sys.argv:
	for k in T:
		if k not in found:
			print('  not a whole text of the code:', k)
