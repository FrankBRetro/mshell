"""MShell for SpriNTtoMac on the simulated Atari of the spasm project: run.py SPASM MSHELL.PRG [test...]
The shells are a small script of this computer, on a terminal of this computer (EMU_SHELL)."""
import glob, os, shutil, subprocess, sys, tempfile, unittest

SPASM, PRG = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
NAME = os.path.basename(PRG)
FOLDER = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), 'MSHELL')
WORK = tempfile.mkdtemp(prefix='gem')
EMU = os.path.join(WORK, 'emu68')

SHELL = r'''printf 'C:\\> \033]777;status;0\007'
while read l; do
    case "$l" in
    many) seq 1 60;;
    bye) exit 3;;
    who) echo "I am $EMU_NAME";;
    title) printf '\033]0;C:\\WORK\007';;
    jobs) printf '\033]777;jobs;1 R gzip -6\0362 S vi x\007';;
    tab) printf '\033]777;newtab\007';;
    window) printf '\033]777;newwin;20/20/400/200/Mine\007';;
    *) echo "said $l";;
    esac
    printf 'C:\\> \033]777;status;0\007'
done
'''


class Tests(unittest.TestCase):
    def setUp(self):
        self.d = tempfile.mkdtemp(dir=WORK)
        os.mkdir(self.d + '/CLIPBRD')
        self.install('')

    def install(self, below):                   # below: the program is in a folder of its own, as on the drive
        if below:
            os.mkdir(os.path.join(self.d, below))
        shutil.copy(PRG, os.path.join(self.d, below, NAME))
        for f in glob.glob(FOLDER + '/MSHELL*.RSC'):
            shutil.copy(f, self.d)
        for n in 'MSH', 'ASH', 'VSH', 'CPM', 'DOS':
            self.put(n + '.TTP', 'x')
        with open(self.d + '/shell.sh', 'w') as f:
            f.write(SHELL)
        self.prg = below + '\\' + NAME if below else NAME
        self.path = 'C:\\' + self.prg

    def put(self, n, s):
        with open(os.path.join(self.d, n), 'wb') as f:
            f.write(s.replace('\n', '\r\n').encode('latin-1'))

    def get(self, n):
        with open(os.path.join(self.d, n), 'rb') as f:
            return f.read().decode('latin-1')

    def go(self, script, *args, start='until C:\\>\n', end='key AltQ\n', rc=0, **env):
        self.put('../s', start + script + end)
        e = dict(os.environ, EMU_SHELL='sh %s/shell.sh' % self.d, EMU_CMD=self.path, EMU_LONG='1', EMU_MULTI='1', EMU_MINT='1', EMU_LOOSE='1', **{'EMU_COLOURS': '256', **{k: str(v) for k, v in env.items()}})
        e = {k: v for k, v in e.items() if v != 'None'}
        r = subprocess.run([EMU, '-max', '4000', '-gem', '../s', self.prg, *args], cwd=self.d, env=e, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=120)
        out = r.stdout.decode('latin-1')
        for p in glob.glob(self.d + '/*.ppm'):
            if os.environ.get('SHOTS'):
                shutil.copy(p, os.path.join(os.environ['SHOTS'], self._testMethodName + '-' + os.path.basename(p)))
            os.remove(p)
        self.assertEqual(r.returncode, rc, out)
        self.assertNotIn('left open', out)
        return out

    QUIT = 'key AltQ\nidle 2\nclicktext Quit\n'
    ENV = 'key AltE\nidle\nexpect MANPATH\n'

    def test_type(self):
        out = self.go('type hello\nkey Return\nuntil said hello\nshot a.ppm\nmenu View|6x8\nidle 3\nshot b.ppm\nmenu View|System font 8x8\nidle 3\nexpect said hello\n')
        self.assertIn('PKILL', out)

    def test_scroll(self):
        self.go('type many\nkey Return\nuntil 60\nabsent 41x\nkey ShiftUp\nidle 2\nshot a.ppm\nexpect 25\nkey ShiftUp\nkey ShiftUp\nidle 2\nexpect many\ntype x\nidle 2\nexpect 60\nmenu File|Clear\nidle\nkey ShiftUp\nidle\nexpect 60\n')

    def test_tabs(self):                        # the bar comes with the second tab, and goes with it. A click behind goes to it
        self.go('key AltT\nidle 5\nexpect 2 MSH\ntype who\nkey Return\nuntil I am MSH.TTP\nclicktext 1 MSH\nidle 5\nabsent I am\nshot a.ppm\nclicktext 2 MSH\nidle 3\nexpect I am MSH\nkey AltW\nidle 5\nabsent 2 MSH\nabsent I am\n')

    def test_bar_click(self):                   # its empty end offers all shells
        self.go('key AltT\nidle 5\nclick 500 51\nshot p.ppm\nkey Down\nkey Down\nkey Return\nidle 9\nexpect 3 ASH\n' + self.QUIT, end='')

    def test_new_shell(self):
        self.go('key AltM\nkey Down\nkey Down\nkey Down\nkey Down\nkey Return\nidle 9\nexpect 2 CPM\nshot c.ppm\ntype who\nkey Return\nuntil I am CPM.TTP\n' + self.QUIT, end='')

    def test_split(self):
        self.go('key AltT\nidle 5\ntype who\nkey Return\nuntil I am\nkey AltD\nidle 5\nabsent 2 MSH\nexpect I am\nclose\nidle 5\nabsent I am\nexpect MSH 1\n')

    def test_own_window(self):                  # a shell asks for a window, and for a tab
        self.go('type window\nkey Return\nidle 20\nexpect Mine\nshot w.ppm\ntype tab\nkey Return\nidle 20\nexpect 2 MSH\n' + self.QUIT, end='')

    def test_ends(self):                        # the shell has ended: a key closes its tab, and the last tab the program
        self.go('type bye\nkey Return\nuntil process finished\nkey Space\n', end='')

    def test_restart(self):
        self.go('type bye\nkey Return\nuntil process finished\nkey AltR\nuntil shell restarted\nidle 5\ntype hello\nkey Return\nuntil said hello\n')

    def test_close(self):                       # a window with several tabs asks first
        self.go('key AltT\nidle 5\nclose\nidle 2\nclicktext Cancel\nidle 3\nexpect 2 MSH\nclose\nidle 2\nclicktext Close\n', end='')

    def test_env(self):                         # the settings of another shell; Save writes them, and the tab gets that shell. The terminal can be used meanwhile
        self.go(self.ENV + 'shot e.ppm\nclick 310 77\nidle 2\nnear 14 0 HOME:\nkey Esc\ntype C:\\ME\nclicktext Save\nidle 20\ntype who\nkey Return\nuntil I am VSH.TTP\nshot v.ppm\n')
        s = self.get('SETTINGS.INF')
        self.assertIn('VSH.HOME=C:\\ME', s)
        self.assertIn('PERSONALITY=vms', s)
        self.assertIn('\r\nHOME=\r\n' if '\r' in s else '\nHOME=\n', s)

    def test_beside(self):                      # nothing waits for the dialog
        self.go(self.ENV + 'rexx 0 SEND 1 hello\\n\nuntil said hello\nexpect MANPATH\nclicktext Cancel\nidle\nabsent MANPATH\n', EMU_REXX=1)

    def test_own_settings(self):                # below the other MShell: its shells, and its settings to begin with
        shutil.rmtree(self.d)
        os.mkdir(self.d)
        os.mkdir(self.d + '/CLIPBRD')
        self.install('SPIDE')
        self.put('MSHELL.INF', 'PATH=C:\\MINE\nPERSONALITY=dos\n')
        self.go('type who\nkey Return\nuntil I am DOS.TTP\n' + self.ENV + 'expect C:\\MINE\nclicktext Save\nidle 5\n')
        self.assertEqual(self.get('MSHELL.INF'), 'PATH=C:\\MINE\r\nPERSONALITY=dos\r\n')
        self.assertIn('PERSONALITY=dos', self.get('SPIDE/SETTINGS.INF'))

    def test_language(self):
        self.put('MSHELL.INF', 'LANG=de\n')
        self.go('menu Datei|Neuer Tab\nidle 5\nexpect 2 MSH\nkey AltE\nidle\nshot g.ppm\nexpect MANPATH\nkey Undo\nidle\nkey AltW\nidle 3\n')

    def test_colours(self):                     # seen at once; Cancel takes them back
        out = self.go('menu View|Custom\nidle 3\nclicktext Amber\nidle 2\nshot c.ppm\nclicktext Cancel\nidle 2\nrexx 0 COLOURS 1\nresult OFF\nmenu View|Custom\nidle 2\nclicktext Ocean\nclicktext OK\nidle 2\nrexx 0 COLOURS 1\nresult ON 124 DDE\n', EMU_REXX=1)
        self.assertIn('COLOUR 12 = 66 0 0', out)

    def test_glass(self):                       # each tab has its own; it is seen at once, Cancel takes it back, and all new tabs begin with it
        parts = lambda out: [tuple(map(int, l.split()[5:7])) for l in out.split('\n') if l.startswith('PART ')]
        mac = dict(EMU_GLASS=40, EMU_DEPTH=32)
        self.assertEqual(set(parts(self.go('idle 3\n', **mac))), {(80, 1)})                  # see-through from the beginning
        out = self.go('menu View|See-through\nidle 3\nexpect The text of tab 1 MSH\nexpect 80 %\nclicktext Blurred\nidle 2\nshot g.ppm\nclicktext Cancel\nidle 3\nabsent The text of tab\n', **mac)
        self.assertIn((80, 0), parts(out))
        self.assertEqual(parts(out)[-1], (80, 1))
        out = self.go('menu View|See-through\nidle 3\ndrag 368 207 215 207\nidle\nexpect 10 %\nclicktext OK\nidle 3\nkey AltT\nidle 9\nexpect 2 MSH\n'
                      'menu View|See-through\nidle 3\nexpect tab 2 MSH\nexpect 10 %\nclicktext As Window\nidle\nclicktext Cancel\nidle\n', **mac)
        self.assertIn((10, 1), parts(out))
        self.assertEqual(parts(out)[-1], (10, 1))
        self.assertEqual(parts(self.go('idle 3\n', **mac))[-1], (10, 1))                    # kept
        self.go('menu View|See-through\nidle 3\nclicktext As Window\nidle\nclicktext OK\nidle 3\n', **mac)
        self.assertEqual(parts(self.go('idle 3\n', **mac))[-1], (40, 1))                    # as the theme says
        self.assertEqual(parts(self.go('idle 3\n')), [])                                    # another system: greyed

    def test_colours_back(self):                # Cancel: the tab looks as before, also with 32 bits a pixel
        pic = []
        for look in '', 'menu View|Custom\nidle 3\nclicktext Amber\nidle 3\nclicktext Cancel\nidle 3\n':
            for e in {}, {'EMU_DEPTH': 32}:
                self.go('idle 3\n' + look + 'over 300 300\nidle 2\nshot q.ppm\n' + 'host cp q.ppm ../q%d\n' % len(pic), **e)
                pic.append(open(os.path.join(self.d, '../q%d' % len(pic)), 'rb').read()[640 * 3 * 21:])          # below the menu bar
        self.assertTrue(pic[0] == pic[2] and pic[1] == pic[3])

    def test_direct(self):                      # 32 bits a pixel: nothing is changed for others
        self.go('menu View|Custom\nidle 3\nclicktext Midnight\nidle 2\nclicktext OK\nidle 3\ntype hello\nkey Return\nuntil said hello\n', EMU_DEPTH=32)

    def test_jobs(self):
        self.go('type jobs\nkey Return\nidle 20\nright 300 200\nidle 3\nshot j.ppm\nkey Down\nkey Down\nkey Return\nkey Down\nkey Down\nkey Return\nuntil said\nexpect bg %2\n')

    def test_copy(self):
        self.go('type hello\nkey Return\nuntil said hello\nmenu Edit|Select all\nidle\nshot a.ppm\nmenu Edit|Copy\nidle\nkey AltT\nidle 9\nkey AltV\nuntil said said hello\n' + self.QUIT, end='')
        self.assertIn('said hello', self.get('CLIPBRD/SCRAP.TXT'))

    def test_mouse(self):                       # a double click takes a word, dragging what is between
        self.go('type hello\nkey Return\nuntil said hello\nclicktext said 2\nidle\nshot d.ppm\nkey AltC\nidle\n')
        self.assertEqual(self.get('CLIPBRD/SCRAP.TXT').strip(), 'said')

    def test_session(self):
        self.go('type title\nkey Return\nidle 20\nexpect C:\\WORK\nkey AltT\nidle 5\nkey AltN\nidle 9\nkey AltS\nkey Esc\ntype TWO.MSS\nkey Return\nidle 3\n' + self.QUIT, end='')
        self.assertEqual(self.get('TWO.MSS').count('WINDOW '), 1 + 2)
        self.assertEqual(self.get('TWO.MSS').count('TAB '), 1 + 3)
        os.rename(self.d + '/TWO.MSS', self.d + '/DEFAULT.MSS')
        self.go('idle 9\nrexx 0 TABS\nresult 3 2 MSH\n' + self.QUIT, end='', EMU_REXX=1)

    def test_script(self):
        self.go('rexx 0 VERSION\nresult MShell 2\nrexx 0 NEWTAB SHELL ash\nresult =2\nrexx 0 TABS\nresult 2 1 ASH\nrexx 0 SELECT 1\nidle 9\nrexx 0 RUN 1 hello\nrexx 0 GETTEXT 1 LINES 3\nresult said hello\nrexx 0 STATUS 1\nresult prompt 0\nrexx 0 CLOSE 2\nrexx 10 SELECT 7\nrexx 0 QUIT\n', end='', EMU_REXX=1)

    def test_no_gdos(self):
        self.go('menu View|Next tab\nidle\nexpect C:\\>\n')

    def test_iconify(self):
        self.go('type hello\nkey Return\nuntil said hello\nmessage 34 0 300 72 72\nidle 3\nabsent said hello\nmessage 35 0 20 640 380\nidle 3\nexpect said hello\ntype again\nkey Return\nuntil said again\n', EMU_AES='410')

    def test_term(self):                        # the system ends all programs: the shells, too
        out = self.go('message 50 0\n', end='')
        self.assertIn('PKILL 6 1', out)

    def test_modes(self):
        for i, e in enumerate(({'EMU_MONO': 1, 'EMU_COLOURS': None}, {'EMU_FONT': '8x8'}, {'EMU_FONT': '10x20'}, {'EMU_LOW': 1, 'EMU_COLOURS': None}, {'EMU_COLOURS': None})):
            with self.subTest(**e):
                low = 'EMU_LOW' in e            # its letters are a picture for the VDI: there is no text to look for
                self.go(('idle 20\n' if low else 'until C:\\>\n') + 'key AltT\nidle 5\ntype hello\nkey Return\n' + ('idle 20' if low else 'until said hello') + '\nshot m%d.ppm\nkey AltW\nidle 3\nabsent said hello\nkey AltE\nidle\nshot n%d.ppm\nkey Undo\nidle\n' % (i, i), start='', **e)


if __name__ == '__main__':
    subprocess.run(['cc', '-std=gnu99', '-O2', '-w', '-o', EMU, *glob.glob(SPASM + '/tests/emu/*.c'), '-lm'], check=True)
    names = [a if '.' in a else 'Tests.' + a for a in sys.argv[3:]]
    del sys.argv[1:]
    try:
        r = unittest.TextTestRunner(verbosity=1).run(unittest.defaultTestLoader.loadTestsFromNames(names or ['Tests'], sys.modules['__main__']))
    finally:
        shutil.rmtree(WORK, True)
    sys.exit(not r.wasSuccessful())
