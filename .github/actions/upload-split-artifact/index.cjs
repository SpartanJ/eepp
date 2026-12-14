'use strict';

const fs = require('fs');
const os = require('os');
const path = require('path');
const { execFileSync } = require('child_process');
const { pipeline } = require('stream/promises');
const { setTimeout } = require('timers/promises');

function input(name, fallback = '') {
	return process.env[`INPUT_${name.toUpperCase()}`] || fallback;
}

function parseSize(value) {
	const match = /^(\d+)([KMG]?)$/i.exec(value);
	if (!match)
		throw new Error(`Invalid size '${value}' (expected e.g. 400M)`);

	const multipliers = {
		'': 1,
		K: 1024,
		M: 1024 * 1024,
		G: 1024 * 1024 * 1024,
	};

	return Number(match[1]) * multipliers[match[2].toUpperCase()];
}

async function writeChunk(source, destination, start, end) {
	await pipeline(
		fs.createReadStream(source, { start, end }),
		fs.createWriteStream(destination)
	);
}

function createUploader(installDir, retentionDays) {
	// The pinned toolkit exposes blob upload separately from artifact creation.
	// Reuse the signed URL on retry so a stalled upload cannot reserve its name twice.
	const internal = path.join(installDir, 'node_modules', '@actions', 'artifact', 'lib', 'internal');
	const { internalArtifactTwirpClient } = require(path.join(internal, 'shared', 'artifact-twirp-client'));
	const { getBackendIdsFromToken } = require(path.join(internal, 'shared', 'util'));
	const { validateArtifactName } = require(path.join(internal, 'upload', 'path-and-artifact-name-validation'));
	const { getExpiration } = require(path.join(internal, 'upload', 'retention'));
	const { getUploadZipSpecification } = require(path.join(internal, 'upload', 'upload-zip-specification'));
	const { createZipUploadStream } = require(path.join(internal, 'upload', 'zip'));
	const { uploadZipToBlobStorage } = require(path.join(internal, 'upload', 'blob-upload'));
	const client = internalArtifactTwirpClient();
	const backendIds = getBackendIdsFromToken();
	const maxAttempts = 3;

	return async (name, partPath) => {
		validateArtifactName(name);
		const zipSpec = getUploadZipSpecification([partPath], path.dirname(partPath));
		const artifact = { ...backendIds, name };
		const created = await client.CreateArtifact({ ...artifact, version: 4, expiresAt: getExpiration(retentionDays) });
		if (!created.ok)
			throw new Error(`Could not create ${name}`);

		let uploaded;
		for (let attempt = 1; attempt <= maxAttempts; ++attempt) {
			const zip = await createZipUploadStream(zipSpec, 0);
			try {
				uploaded = await uploadZipToBlobStorage(created.signedUploadUrl, zip);
				break;
			} catch (error) {
				if (error.message !== 'Upload progress stalled.' || attempt === maxAttempts)
					throw new Error(`Could not upload ${name}: ${error.message || error.name}`, { cause: error });
				console.warn(`::warning::${name} upload stalled on attempt ${attempt}/${maxAttempts}. Retrying.`);
			} finally {
				zip.destroy();
			}
			await setTimeout(2000 * attempt);
		}

		const finalized = await client.FinalizeArtifact({
			...artifact,
			size: String(uploaded.uploadSize),
			hash: uploaded.sha256Hash ? { value: `sha256:${uploaded.sha256Hash}` } : undefined,
		});
		if (!finalized.ok)
			throw new Error(`Could not finalize ${name}`);
		console.log(`Uploaded ${name}: id=${finalized.artifactId}, size=${uploaded.uploadSize}`);
	};
}

async function main() {
	const archiveArg = input('archive');
	const artifactPrefix = input('artifact_prefix', 'eepp-dev-linux-x86_64');
	const chunkSizeArg = input('chunk_size', '400M');
	const retentionDaysArg = input('retention_days', '5');
	const maxPartsArg = input('max_parts', '8');

	if (!archiveArg)
		throw new Error("Missing required input 'archive'");

	const archive = path.resolve(archiveArg);
	const chunkSize = parseSize(chunkSizeArg);
	const retentionDays = Number(retentionDaysArg);
	const maxParts = Number(maxPartsArg);
	const stat = await fs.promises.stat(archive);

	if (!stat.isFile())
		throw new Error(`Not a regular file: ${archive}`);
	if (!Number.isInteger(retentionDays) || retentionDays < 1)
		throw new Error(`Invalid retention days: ${retentionDaysArg}`);
	if (!Number.isInteger(maxParts) || maxParts < 1)
		throw new Error(`Invalid max parts: ${maxPartsArg}`);

	const partCount = Math.ceil(stat.size / chunkSize);
	if (partCount > maxParts) {
		throw new Error(
			`Archive requires ${partCount} artifacts at ${chunkSizeArg} per part, ` +
			`but the configured maximum is ${maxParts}. Increase the chunk size or artifact budget.`
		);
	}

	const installDir = path.join(
		process.env.RUNNER_TEMP || os.tmpdir(),
		'eepp-artifact-uploader'
	);
	fs.mkdirSync(installDir, { recursive: true });

	console.log('Installing @actions/artifact@5.0.3...');
	execFileSync(
		'npm',
		[
			'install',
			'--no-save',
			'--no-package-lock',
			'--prefix',
			installDir,
			'@actions/artifact@5.0.3',
		],
		{ stdio: 'inherit' }
	);

	const uploadPart = createUploader(installDir, retentionDays);
	const suffixWidth = Math.max(2, String(partCount - 1).length);

	console.log(
		`Uploading ${archive} (${stat.size} bytes) as ${partCount} artifact part(s) of at most ${chunkSizeArg}`
	);

	for (let index = 0; index < partCount; ++index) {
		const suffix = String(index).padStart(suffixWidth, '0');
		const partPath = `${archive}.part-${suffix}`;
		const start = index * chunkSize;
		const end = Math.min(stat.size, start + chunkSize) - 1;
		const artifactName = `${artifactPrefix}-part-${suffix}`;

		console.log(
			`Creating ${path.basename(partPath)} (${start}-${end}, ${end - start + 1} bytes)`
		);
		try {
			await writeChunk(archive, partPath, start, end);
			await uploadPart(artifactName, partPath);
		} finally {
			await fs.promises.rm(partPath, { force: true });
		}
	}
}

main().catch((error) => {
	console.error(error.stack || error.message || error);
	process.exit(1);
});
