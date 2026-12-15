# Match the build ID recorded by RuntimeLog, including after later rebuilds.
file(SHA256 "${EXE}" binary_hash)
string(SUBSTRING "${binary_hash}" 0 16 build_id)
get_filename_component(output_dir "${EXE}" DIRECTORY)
file(MAKE_DIRECTORY "${output_dir}/symbols")
file(RENAME "${EXE}.debug" "${output_dir}/symbols/ProbeStation-${build_id}.debug")
