'use strict';
// Sintonía: fórmulas compuestas en los textos («en LaTeX, o casi, no planas»).
// Un subconjunto de LaTeX pasado a MathML, que Firefox dibuja de serie: sin bajar nada de fuera y con la política de
// seguridad de la página (sólo lo propio). En un texto, $…$ va en línea y $$…$$ aparte, centrada.
// Admite: letras, números y operadores; ^ y _ (con {…} o un solo símbolo); \frac{}{}, \sqrt{}, \hat{}, \bar{},
// \tilde{}, \text{}, \operatorname{}; letras griegas; \sum, \cdot, \times, \approx, \le, \ge, \ne, \pm, \to,
// \infty, \in, \ldots, \lfloor, \rfloor, \Re, \Im, \arg, \log, \sin, \cos, \min, \max, \lvert, \rvert, \left y \right
// (se ignoran: los delimitadores se estiran solos), y los espacios \, \; \quad.

const TEX_SIMBOLOS = {
  alpha: 'α', beta: 'β', gamma: 'γ', delta: 'δ', epsilon: 'ε', zeta: 'ζ', eta: 'η', theta: 'θ', kappa: 'κ', lambda: 'λ',
  mu: 'μ', nu: 'ν', xi: 'ξ', pi: 'π', rho: 'ρ', sigma: 'σ', tau: 'τ', phi: 'ϕ', varphi: 'φ', chi: 'χ', psi: 'ψ', omega: 'ω',
  Delta: 'Δ', Gamma: 'Γ', Theta: 'Θ', Lambda: 'Λ', Sigma: 'Σ', Phi: 'Φ', Psi: 'Ψ', Omega: 'Ω', Pi: 'Π',
};
const TEX_OPERADORES = {
  cdot: '·', times: '×', approx: '≈', le: '≤', ge: '≥', ne: '≠', pm: '±', to: '→', infty: '∞', in: '∈', ldots: '…',
  lfloor: '⌊', rfloor: '⌋', lvert: '|', rvert: '|', mid: '|', leftarrow: '←', gets: '←', sum: '∑', prod: '∏',
  Re: 'Re', Im: 'Im', oplus: '⊕', propto: '∝', ast: '∗', star: '⋆', langle: '⟨', rangle: '⟩', equiv: '≡',
};
const TEX_FUNCIONES = ['arg', 'log', 'ln', 'sin', 'cos', 'tan', 'min', 'max', 'exp', 'Re', 'Im', 'mod'];
const escMath = s => s.replace(/[&<>"]/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c]));

/// TeX (el subconjunto de arriba) → el interior de un <math>.
function texAMathML(tex) {
  let i = 0;
  const n = tex.length;
  const espacios = () => { while (i < n && tex[i] === ' ') i++; };
  // un átomo: un grupo {…}, una orden \x o un símbolo
  function atomo() {
    espacios();
    if (i >= n) return '';
    const c = tex[i];
    if (c === '{') { i++; const r = lista('}'); i++; return `<mrow>${r}</mrow>`; }
    if (c === '\\') {
      i++;
      let nombre = '';
      while (i < n && /[a-zA-Z]/.test(tex[i])) nombre += tex[i++];
      if (!nombre) {
        const s = tex[i++];   // \, \; \{ \} \|
        if (s === ',' || s === ';' || s === ' ') return '<mspace width="0.2em"/>';
        return `<mo>${escMath(s)}</mo>`;
      }
      if (nombre === 'frac') { const a = atomo(), b = atomo(); return `<mfrac>${a}${b}</mfrac>`; }
      if (nombre === 'sqrt') return `<msqrt>${atomo()}</msqrt>`;
      if (nombre === 'hat' || nombre === 'bar' || nombre === 'tilde')
        return `<mover accent="true">${atomo()}<mo>${{ hat: '^', bar: '¯', tilde: '~' }[nombre]}</mo></mover>`;
      if (nombre === 'text' || nombre === 'operatorname' || nombre === 'mathrm') {
        espacios();
        let t = '';
        if (tex[i] === '{') { i++; let prof = 1; while (i < n && prof) { if (tex[i] === '{') prof++; else if (tex[i] === '}') prof--; if (prof) t += tex[i]; i++; } }
        return nombre === 'text' ? `<mtext>${escMath(t)}</mtext>` : `<mi mathvariant="normal">${escMath(t)}</mi><mspace width="0.15em"/>`;
      }
      if (nombre === 'left') {
        // \left( … \right): un grupo con sus delimitadores estirados a la altura de lo de dentro
        const abre = estirar(atomo());
        const dentro = lista(() => tex.startsWith('\\right', i));
        if (tex.startsWith('\\right', i)) i += 6;
        const cierra = estirar(atomo());
        return `<mrow>${abre}${dentro}${cierra}</mrow>`;
      }
      if (nombre === 'right') return atomo();
      if (nombre === 'quad') return '<mspace width="1em"/>';
      if (nombre === 'qquad') return '<mspace width="2em"/>';
      if (nombre === 'bmod') return '<mspace width="0.3em"/><mi mathvariant="normal">mod</mi><mspace width="0.3em"/>';
      if (TEX_SIMBOLOS[nombre]) return `<mi>${TEX_SIMBOLOS[nombre]}</mi>`;
      if (TEX_FUNCIONES.includes(nombre)) return `<mi mathvariant="normal">${nombre}</mi><mspace width="0.15em"/>`;
      if (TEX_OPERADORES[nombre]) return `<mo>${TEX_OPERADORES[nombre]}</mo>`;
      return `<mi>${escMath(nombre)}</mi>`;
    }
    i++;
    if (/[0-9.]/.test(c)) {
      let num = c;
      while (i < n && /[0-9.,]/.test(tex[i]) && !(tex[i] === ',' && !/[0-9]/.test(tex[i + 1] || ''))) num += tex[i++];
      return `<mn>${num}</mn>`;
    }
    if (/[a-zA-Z]/.test(c)) return `<mi>${c}</mi>`;
    if (/[α-ωΑ-Ω]/.test(c)) return `<mi>${c}</mi>`;
    if (c === '*') return '<mo>∗</mo>';
    if (c === '-' || c === '−') return '<mo>−</mo>';
    if (c === "'") return '<mo>′</mo>';
    if (c === '|') return '<mo lspace="0.05em" rspace="0.05em">|</mo>';   // las barras de módulo, pegadas a lo de dentro
    return `<mo>${escMath(c)}</mo>`;
  }
  const estirar = mo => mo.replace(/^<mo>/, '<mo stretchy="true" symmetric="true">');
  // una secuencia hasta `fin` (un carácter, o una función que dice si se ha llegado), con ^ y _ pegados al átomo anterior
  function lista(fin) {
    const acabado = () => i >= n || (typeof fin === 'function' ? fin() : tex[i] === fin);
    let out = '';
    while (!acabado()) {
      espacios();
      if (acabado()) break;
      let base = atomo();
      espacios();
      let sub = null, sup = null;
      while (i < n && (tex[i] === '^' || tex[i] === '_')) {
        const t = tex[i++];
        const a = atomo();
        if (t === '^') sup = a; else sub = a;
        espacios();
      }
      // los sumatorios, con los límites encima y debajo (en línea, Firefox los pone al lado solo)
      const grande = /^<mo>[∑∏]<\/mo>$/.test(base);
      if (sub && sup) base = grande ? `<munderover>${base}${sub}${sup}</munderover>` : `<msubsup>${base}${sub}${sup}</msubsup>`;
      else if (sup) base = grande ? `<mover>${base}${sup}</mover>` : `<msup>${base}${sup}</msup>`;
      else if (sub) base = grande ? `<munder>${base}${sub}</munder>` : `<msub>${base}${sub}</msub>`;
      out += base;
    }
    return out;
  }
  return lista(() => false);
}

/// Un texto con fórmulas: $$…$$ aparte y $…$ en línea. El resto se deja tal cual (puede llevar HTML).
function conFormulas(texto) {
  return texto
    .replace(/\$\$([^$]+)\$\$/g, (_, t) => `<math display="block">${texAMathML(t.trim())}</math>`)
    .replace(/\$([^$]+)\$/g, (_, t) => `<math>${texAMathML(t.trim())}</math>`);
}
