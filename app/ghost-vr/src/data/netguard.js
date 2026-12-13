// Imported first by index.jsx: every request and download waits for a free network slot (net.js).
import {Downloads, Http} from '@ps5-react/core';
import {guardNetwork} from './net.js';

guardNetwork({Downloads, Http});
