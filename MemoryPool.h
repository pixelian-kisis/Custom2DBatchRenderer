#pragma once
#include <cstddef>
#include <cstdint>
#include <utility>
#include <new>

template <typename T, size_t BlockCount = 60000>
class CustomMemoryPool {
private:
    union Node {
        // 객체 저장 공간
        alignas(alignof(T)) char storage[sizeof(T)];
        // 반환된 미사용 슬롯일 때는 다음 가용 노드를 가리키는 포인터로 활용
        Node* next;
    };

    Node* m_MemoryBlock; // 사전 할당된 연속 메모리 블록
    Node* m_FreeListHead; // 첫 번째 가용 슬롯 포인터
    size_t m_ActiveCount;

public:
    CustomMemoryPool() : m_MemoryBlock(nullptr), m_FreeListHead(nullptr), m_ActiveCount(0) {
        // 1회 힙 사전 할당 (Cache Line 정렬)
        m_MemoryBlock = static_cast<Node*>(::operator new(sizeof(Node) * BlockCount));

        // Free-List 초기 연결 (포인터 체이닝)
        for (size_t i = 0; i < BlockCount - 1; ++i) {
            m_MemoryBlock[i].next = &m_MemoryBlock[i + 1];
        }
        m_MemoryBlock[BlockCount - 1].next = nullptr;
        m_FreeListHead = &m_MemoryBlock[0];
    }

    ~CustomMemoryPool() {
        if (m_MemoryBlock) {
            ::operator delete(m_MemoryBlock);
            m_MemoryBlock = nullptr;
        }
    }

    // O(1) 할당 및 Placement New 객체 생성
    template <typename... Args>
    T* Allocate(Args&&... args) {
        if (!m_FreeListHead) return nullptr; // 풀 고갈

        Node* node = m_FreeListHead;
        m_FreeListHead = m_FreeListHead->next; // 가용 헤드 전진
        m_ActiveCount++;

        // 취득한 메모리 위치에 생성자 호출 (Placement New)
        return new (node->storage) T(std::forward<Args>(args)...);
    }

    // O(1) 해제 및 소멸자 호출
    void Deallocate(T* ptr) {
        if (!ptr) return;

        // 명시적 소멸자 호출
        ptr->~T();

        // 노드 메모리를 가용 리스트 헤드에 반환
        Node* node = reinterpret_cast<Node*>(ptr);
        node->next = m_FreeListHead;
        m_FreeListHead = node;
        m_ActiveCount--;
    }

    size_t GetActiveCount() const { return m_ActiveCount; }
    size_t GetCapacity() const { return BlockCount; }
};