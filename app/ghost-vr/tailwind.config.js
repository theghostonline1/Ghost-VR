// Ghost VR theme: the theghostonline purple for the chrome, and one colour per VR type for the
// games (cards, focus, glows, the controller light). src/theme.js holds the same type colours.
export default {theme: {extend: {
  colors: {
    ink: '#0d0c16', panel: '#16142a', raised: '#1f1c36', lifted: '#29254a', line: '#332e55',
    muted: '#9b97b8', soft: '#d0cce6', snow: '#f4f2fa',
    accent: '#8466ff', 'accent-lo': '#5b3df0', 'accent-hi': '#a08aff',
    good: '#4cc38a', warn: '#f5b82e', bad: '#ff5d73',
    psvr: '#3d7dff', ps5vr: '#ffffff', openvr: '#2bd46b', openxr: '#18c6d0', uevr: '#ff8a1f', refw: '#f04848',
    realvr: '#f0479a', mod: '#c6e03a', other: '#f5b82e',
  },
  fontFamily: {
    inter: './assets/Inter-Regular.ttf', mid: './assets/Inter-Medium.ttf',
    semi: './assets/Inter-SemiBold.ttf', heavy: './assets/Inter-Bold.ttf',
  },
}}};
