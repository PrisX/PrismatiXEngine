// The ajv options contract validation uses, shared by the precompiled
// validators (contract-validators-build.ts) and the runtime fallback in
// contracts.ts so both produce the same code and the same errors.
export const contractAjvOptions = {allErrors: true, strict: true, allowUnionTypes: true} as const;
