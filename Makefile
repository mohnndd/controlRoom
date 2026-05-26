CXX     = g++
CXXFLAGS = -std=c++17 -O2 -Wall -Wextra
LIBS    = -lncurses

TARGET  = control_room
SRC     = main.cpp

$(TARGET): $(SRC)
	$(CXX) $(CXXFLAGS) -o $(TARGET) $(SRC) $(LIBS)

clean:
	rm -f $(TARGET)

run: $(TARGET)
	./$(TARGET)

.PHONY: clean run
