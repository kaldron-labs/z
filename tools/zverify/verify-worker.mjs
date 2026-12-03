import { parentPort, workerData } from 'node:worker_threads';
import { inspectDocLinks } from './docs.mjs';
import { parseMarkdown } from './markdown.mjs';
import { makeContext } from './context.mjs';
import { verifyCppFile } from './cpp.mjs';

const { root, selection, active, evidence, docs } = workerData;

parentPort.on('message', task => {
  const context = makeContext({ root }, selection, parseMarkdown);
  try {
    if (task.markdown) inspectDocLinks(context, task.file, docs);
    else verifyCppFile(context, task, active, evidence);
  } catch (error) {
    context.error(task.file, 'verification', error.message);
    context.gap(task.file, 'Source verification could not complete');
  }
  const { findings, errors, gaps, consulted } = context;
  parentPort.postMessage({ findings, errors, gaps, consulted });
});
