import { parentPort, workerData } from 'node:worker_threads';
import { buildAst } from './ast.mjs';
import { summarizeAst } from './cpp.mjs';

parentPort.postMessage(await buildAst(workerData, ast => summarizeAst(workerData, ast)));
