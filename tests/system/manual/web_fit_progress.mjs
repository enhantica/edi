import assert from 'node:assert/strict';
import {FIT_STEP} from '../../fixtures/e04_t11_wasm/browser_observations.mjs';

function live(state) {
  return state?.running === true && state.visible === true;
}

function stepOf(state) {
  return typeof state.text === 'string' ? FIT_STEP.exec(state.text) : null;
}

export function isLiveFitProgress(state) {
  return live(state) && Number.isSafeInteger(Number(stepOf(state)?.[2]));
}

// The observer can miss whole stages between frames. Every stage it sees must
// be valid, and a later frame cannot return to a previous stage or iteration.
function orderedIterations(states, finalIteration) {
  if (!Array.isArray(states) || !Number.isSafeInteger(finalIteration) || finalIteration < 1) return null;
  let previousStage = -1;
  let previousIteration = 0;
  const iterations = [];
  for (const state of states) {
    if (!live(state)) continue;
    const match = stepOf(state);
    if (!match) return null;
    const stage = match[1] === 'Preparing' ? 0 : match[1] === 'Finishing' ? 2 : 1;
    if (stage < previousStage) return null;
    previousStage = stage;
    if (match[1] === 'Fitting' && previousIteration > 0) return null;
    if (match[2] === undefined) continue;
    const iteration = Number(match[2]);
    if (!Number.isSafeInteger(iteration) || iteration > finalIteration || iteration < previousIteration) return null;
    iterations.push(iteration);
    previousIteration = iteration;
  }
  return previousStage >= 0 ? iterations : null;
}

export function observesOrderedFitProgress(states, finalIteration) {
  return (orderedIterations(states, finalIteration)?.length ?? 0) > 0;
}

// The page draws no frame while the app is busy, so a fit of a tenth of a second can go from
// Preparing to its end between two frames. The step text stays after the fit: Finishing, seen
// running or in the first sample after it, shows that the fit left Preparing and reached its end.
function leftPreparingBetweenFrames(states) {
  const first = states.find(live);
  const last = states.findLastIndex(live);
  const after = states[last + 1];
  const ending = stepOf(states[last])?.[1] === 'Finishing' ? states[last] : after?.running === false ? after : null;
  return stepOf(first)?.[1] === 'Preparing' && ending !== null && stepOf(ending)?.[1] === 'Finishing';
}

export function observesShortFitProgress(states, finalIteration) {
  // A short fit can finish all numbered updates between two browser frames.
  const iterations = orderedIterations(states, finalIteration);
  return iterations !== null && (iterations.length > 0 ||
    states.some(state => live(state) && stepOf(state)?.[1] === 'Fitting') ||
    leftPreparingBetweenFrames(states));
}

export function advancesLiveFitProgress(states, finalIteration) {
  const iterations = orderedIterations(states, finalIteration);
  return iterations !== null &&
    new Set(iterations.filter(iteration => iteration < finalIteration)).size >= 2;
}

function validate(state) {
  assert(state && typeof state.running === 'boolean' && typeof state.visible === 'boolean' &&
    typeof state.text === 'string',
    'The native progress hook must return actual running, effective bar visibility and live text');
}

export async function beginFitProgress(evaluate) {
  assert.equal(await evaluate('typeof window.ediFitProgress'), 'function',
    'The web app must expose ediFitProgress to read the actual native fit and its progress bar');
  const initial = await evaluate('window.ediFitProgress()');
  validate(initial);
  assert.equal(initial.running, false,
    'Native progress sampling must begin before the real fitting action starts');
  await evaluate(`(() => {
    window.__e04NativeProgress = [];
    window.__e04NativeProgressError = null;
    window.__e04NativeProgressActive = true;
    window.__e04NativeProgressDone = (async () => {
      try {
        while (window.__e04NativeProgressActive) {
          const state = await window.ediFitProgress();
          window.__e04NativeProgress.push({...state, sampledAt:performance.now()});
          await new Promise(resolve => requestAnimationFrame(resolve));
        }
      } catch (error) {
        window.__e04NativeProgressError = String(error);
      }
    })();
  })()`);
  return initial;
}

export async function endFitProgress(evaluate) {
  const result = await evaluate(`(async () => {
    window.__e04NativeProgressActive = false;
    await window.__e04NativeProgressDone;
    return {states:window.__e04NativeProgress, error:window.__e04NativeProgressError};
  })()`);
  assert.equal(result.error, null,
    'Every live native progress sample must complete without a page-hook exception');
  assert(Array.isArray(result.states) && result.states.length > 0,
    'The native progress observer must record actual hook samples during the browser workflow');
  for (const state of result.states) validate(state);
  return result.states;
}
