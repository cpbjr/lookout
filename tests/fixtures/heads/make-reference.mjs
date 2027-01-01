// Writes reference.json: HQ 2's own head pictures, for Lookout's port to match byte for byte.
// Usage: node --experimental-strip-types make-reference.mjs <Hermes HQ checkout> [revision]
// It reads HQ's heads from git at that revision (origin/HEAD by default) into a scratch folder, so the
// checkout's work tree is left alone, and runs them under Node.
import { execFileSync } from 'node:child_process'
import { mkdtempSync, mkdirSync, writeFileSync } from 'node:fs'
import { tmpdir } from 'node:os'
import { dirname, join } from 'node:path'
import { fileURLToPath, pathToFileURL } from 'node:url'

const [repo, revision = 'origin/HEAD'] = process.argv.slice(2)
if (!repo) throw Error('Name a Hermes HQ checkout.')
const commit = execFileSync('git', ['-C', repo, 'rev-parse', revision], { encoding: 'utf8' }).trim()
const scratch = mkdtempSync(join(tmpdir(), 'hq-heads-'))
const files = ['heads/head.ts', 'heads/render.ts', 'heads/robot.ts', 'heads/parts.ts', 'heads/shapes.ts', 'heads/hq.ts',
  'heads/matrix.ts', 'heads/hq-art.json']
for (const file of files) {
  let text = execFileSync('git', ['-C', repo, 'show', `${commit}:v2/src/hq/${file}`], { encoding: 'utf8' })
  if (file.endsWith('.ts')) text = text.replace(/from '(\.[^']*?)(?<!\.ts|\.json)'/g, "from '$1.ts'")
  mkdirSync(dirname(join(scratch, 'hq', file)), { recursive: true })
  writeFileSync(join(scratch, 'hq', file), text)
}
mkdirSync(join(scratch, 'shared'), { recursive: true })
writeFileSync(join(scratch, 'shared', 'faceActivity.ts'), 'export type FaceActivity = string\n')
const at = path => pathToFileURL(join(scratch, 'hq', 'heads', path)).href
const { headMarkup } = await import(at('render.ts'))
const { defaultHead, parseHead, nameHash } = await import(at('head.ts'))

const base = { v: 6, seed: 416723, color: 'sky' }
const cases = []
const add = (head, size, pose, front) => cases.push({ head, size, ...(pose && { pose }), ...(front && { front }), svg: headMarkup(head, 'p', { size, pose, front }) })
// HQ, the default theme: every form, a few colours, the accent dot, ink and paper.
const hqForms = ['cloud', 'pill', 'round', 'square', 'hex', 'drop', 'flower', 'sparkle', 'clover', 'heart', 'sun', 'triangle', 'house',
  'cat', 'bear', 'bunny', 'ghost', 'crown', 'flame', 'leaf', 'mushroom', 'blob', 'star']
hqForms.forEach((form, i) => add({ ...base, theme: 'hq', form, color: ['lilac', 'sky', 'teal', 'grass', 'peach', 'pink', 'ink', 'paper', 'wine'][i % 9], accentDot: i % 3 === 0 }, 36))
add({ ...base, theme: 'hq', form: 'cloud', color: 'ink', accentDot: true }, 64, 'thinking')
add({ ...base, theme: 'hq', form: 'sparkle', color: 'lilac', accentDot: true }, 24, undefined, true)
// Robot: every shape, each shell, antenna, ears and visor.
const shapes = ['dome', 'blob', 'puff', 'pebble', 'shield', 'diamond', 'cat', 'ghost', 'cloud', 'heart', 'star', 'drop']
shapes.forEach((shape, i) => add({ ...base, theme: 'robot', shape, color: ['ink', 'mint', 'teal', 'lilac', 'pink', 'coral', 'paper', 'red'][i % 8],
  shell: ['ink', 'color', 'duo', 'chrome'][i % 4], antenna: ['none', 'bulb', 'twin', 'bolt', 'ring'][i % 5], ears: ['none', 'headset', 'bolts', 'fins'][i % 4],
  visor: ['band', 'goggles', 'screen', 'none'][i % 4], face: 'visor', seed: 1000 + i * 7919 }, 48, i % 3 === 2 ? 'thinking' : undefined))
// Matrix: every outline, small and large, at rest and in a pose.
const outlines = ['round', 'square', 'tall', 'wide', 'pebble', 'cloud', 'arch', 'shield', 'drop', 'leaf', 'hex', 'octagon', 'heart']
outlines.forEach((form, i) => add({ ...base, theme: 'matrix', form, color: i % 4 === 0 ? 'ink' : ['cobalt', 'grass', 'coral', 'grape'][i % 4] }, [24, 48, 96][i % 3],
  ['thinking', undefined, 'reading', 'running', 'writing', 'browsing', 'messaging', 'creating', 'success', 'failure', 'searching', 'replying', 'asking'][i]))
// Dots, Orb, Pixel and Emoji, on each tile.
const tiles = ['dark', 'light', 'color']
;['face', 'grid', 'bloom', 'ring', 'spark', 'wave'].forEach((pattern, i) => add({ ...base, theme: 'dots', pattern, tile: tiles[i % 3], color: ['sky', 'ink', 'pink'][i % 3] }, i % 2 ? 96 : 40, i === 2 ? 'replying' : i === 3 ? 'thinking' : undefined))
;[3, 77, 4242, 98765, 1234567].forEach((seed, i) => add({ ...base, theme: 'orb', seed, tile: tiles[i % 3], color: ['ink', 'lilac', 'teal', 'grape', 'paper'][i], eyes: i % 2 === 0 }, 48, i === 1 ? 'thinking' : undefined))
;[1, 2, 3, 5, 8, 13, 21, 34, 55, 89].forEach((seed, i) => add({ ...base, theme: 'pixel', seed, tile: tiles[i % 3], color: ['mint', 'coral', 'sky', 'butter', 'ink'][i % 5] }, 48))
;['✨', 'AB', 'q', '🦊', '  ', 'x7z'].forEach((glyph, i) => add({ ...base, theme: 'glyph', glyph, tile: tiles[i % 3], color: ['ink', 'teal', 'pink'][i % 3] }, 48))

// Default heads and stored heads, as HQ reads them.
const profiles = ['default', 'ivy', 'hermes', 'inbox', 'otto', 'finance', 'maple-revenue-operator', 'Scout', '  ', 'bike-shop', 'Ærø', '🦊']
const defaults = profiles.map(profile => ({ profile, hash: nameHash(profile.trim().toLowerCase() || 'default'), head: defaultHead(profile) }))
const stored = [
  { theme: 'hq', form: 'moon', color: 'lilac', tile: 'dark', accentDot: 'yes' },
  { theme: 'matrix', form: 'pill', look: 'nope' },
  { shape: 'cat', face: 'wink' },
  { theme: 'dots', v: 3, seed: 99, pattern: 'face' },
  { theme: 'dots', v: 4, seed: 99, pattern: 'face' },
  { theme: 'glyph', glyph: '  hi there 🦊 ' },
  { theme: 'robot', headset: true, seed: 1e12 },
  { theme: 'orb', seed: 2.5, eyes: false },
  { theme: 'nope' },
].map(raw => ({ raw, head: parseHead(raw) }))

const out = join(dirname(fileURLToPath(import.meta.url)), 'reference.json')
writeFileSync(out, JSON.stringify({ hq: commit, cases, defaults, stored }, null, 1) + '\n')
console.log(`${cases.length} pictures from ${commit.slice(0, 8)} in ${out}`)
