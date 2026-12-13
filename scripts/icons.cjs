// 只调整留白与底色，品牌轮廓来自同一个 SVG Logos 版本。
const fs = require('node:fs');
const path = require('node:path');
const { Resvg } = require('@resvg/resvg-js');

const out = process.argv[2];
fs.mkdirSync(out, { recursive: true });
for (const brand of ['google', 'youtube', 'github', 'openai', 'claude', 'gemini',
                     'cloudflare', 'microsoft', 'x', 'telegram', 'discord']) {
    const source = fs.readFileSync(path.join(__dirname, '../assets/icons', brand + '.svg'), 'utf8');
    const svg = source.slice(source.indexOf('<svg'))
        .replace(/width="[^"]+"/, 'width="192" x="32"')
        .replace(/height="[^"]+"/, 'height="192" y="32"');
    const badge = `<svg xmlns="http://www.w3.org/2000/svg" width="256" height="256">
        <circle cx="128" cy="128" r="128" fill="white"/>${svg}</svg>`;
    const png = new Resvg(badge).render().asPng();
    fs.writeFileSync(path.join(out, (brand === 'openai' ? 'chatgpt' : brand) + '.png'), png);
}
