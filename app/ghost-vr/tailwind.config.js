// Ghost VR theme: night blues for the chrome, as the lens behind it (app/tools/night.py), and one colour per VR
// type for the games (cards, focus, glows, the controller light). src/theme.js holds the same type colours.
// `heavy` is Outfit, for titles and anything that should stand out; the rest is Inter.
export default {theme: {extend: {
  colors: {
    ink: '#070a15', panel: '#0e1428', raised: '#18213c', lifted: '#26335a', line: '#2c3a60',
    muted: '#93a1c4', soft: '#c9d3ec', snow: '#f4f7ff',
    accent: '#5f7dff', 'accent-lo': '#3f55d8', 'accent-hi': '#8fb0ff',
    good: '#4cc38a', warn: '#f5b82e', bad: '#ff5d73',
    psvr: '#3d7dff', ps5vr: '#ffffff', openvr: '#2bd46b', openxr: '#18c6d0', uevr: '#ff8a1f', refw: '#f04848',
    realvr: '#f0479a', mod: '#c6e03a', other: '#f5b82e',
  },
  fontFamily: {
    inter: './assets/Inter-Regular.ttf', mid: './assets/Inter-Medium.ttf',
    semi: './assets/Inter-SemiBold.ttf', heavy: './assets/Outfit-SemiBold.ttf',
  },
}}};
