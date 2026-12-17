#ifndef MYGIT_LINKED_QUEUE_H
#define MYGIT_LINKED_QUEUE_H

#include <cstddef>
#include <utility>

namespace mygit {

template <typename T>
struct QueueNode {
    T data;
    QueueNode* next = nullptr;

    explicit QueueNode(const T& value) : data(value), next(nullptr) {}
    explicit QueueNode(T&& value) : data(std::move(value)), next(nullptr) {}
};

/**
 * @brief Custom singly-linked FIFO queue with front and rear pointers.
 *
 * Invariants:
 *  - count_ == 0  <=>  front_ == nullptr && rear_ == nullptr
 *  - count_ == 1  <=>  front_ == rear_ && front_ != nullptr && front_->next == nullptr
 *  - count_ > 1   <=>  front_ != nullptr && rear_ != nullptr && rear_->next == nullptr
 */
template <typename T>
class LinkedQueue {
public:
    LinkedQueue() noexcept = default;

    ~LinkedQueue() {
        clear();
    }

    LinkedQueue(const LinkedQueue&) = delete;
    LinkedQueue& operator=(const LinkedQueue&) = delete;

    LinkedQueue(LinkedQueue&& other) noexcept
        : front_(other.front_), rear_(other.rear_), count_(other.count_) {
        other.front_ = nullptr;
        other.rear_ = nullptr;
        other.count_ = 0;
    }

    LinkedQueue& operator=(LinkedQueue&& other) noexcept {
        if (this == &other) {
            return *this;
        }
        clear();
        front_ = other.front_;
        rear_ = other.rear_;
        count_ = other.count_;
        other.front_ = nullptr;
        other.rear_ = nullptr;
        other.count_ = 0;
        return *this;
    }

    // Appends item at rear in O(1) time.
    void enqueue(const T& item) {
        QueueNode<T>* node = new QueueNode<T>(item);
        if (rear_ == nullptr) {
            front_ = node;
            rear_ = node;
        } else {
            rear_->next = node;
            rear_ = node;
        }
        ++count_;
    }

    // Appends moved item at rear in O(1) time.
    void enqueue(T&& item) {
        QueueNode<T>* node = new QueueNode<T>(std::move(item));
        if (rear_ == nullptr) {
            front_ = node;
            rear_ = node;
        } else {
            rear_->next = node;
            rear_ = node;
        }
        ++count_;
    }

    // Removes front item into outItem in O(1) time; returns false if empty.
    bool dequeue(T& outItem) {
        if (front_ == nullptr) {
            return false;
        }
        QueueNode<T>* oldFront = front_;
        outItem = std::move(oldFront->data);
        front_ = front_->next;
        if (front_ == nullptr) {
            rear_ = nullptr;
        }
        delete oldFront;
        --count_;
        return true;
    }

    // Returns read-only pointer to front item in O(1) time, or nullptr if empty.
    const T* peek() const noexcept {
        return (front_ != nullptr) ? &front_->data : nullptr;
    }

    bool isEmpty() const noexcept {
        return count_ == 0;
    }

    std::size_t size() const noexcept {
        return count_;
    }

    // Iteratively frees all nodes in O(N) time.
    void clear() noexcept {
        QueueNode<T>* current = front_;
        while (current != nullptr) {
            QueueNode<T>* nextNode = current->next;
            delete current;
            current = nextNode;
        }
        front_ = nullptr;
        rear_ = nullptr;
        count_ = 0;
    }

private:
    QueueNode<T>* front_ = nullptr;
    QueueNode<T>* rear_ = nullptr;
    std::size_t count_ = 0;
};

}  // namespace mygit

#endif  // MYGIT_LINKED_QUEUE_H
