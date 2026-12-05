local f = io.popen("echo z-popen | wc -c"); print("popen", f:read("a")); f:close()
print("execute", os.execute("echo z-execute | cat"))
