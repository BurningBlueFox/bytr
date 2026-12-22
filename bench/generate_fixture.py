"""Write a reproducible, synthetic 5,000-record C++ header on stdout."""
print("namespace loadtest {")
for index in range(5000):
    print(f"struct Type{index} {{ bool active; unsigned long long id; unsigned short life; float speed; unsigned char kind; }};")
print("}")
