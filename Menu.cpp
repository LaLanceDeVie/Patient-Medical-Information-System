#include "Menu.h"
#include <iostream>
#include <limits>
#include <string>
#include <vector>

void Node::setChildrensParent(std::vector<Node*> children) {
    for (auto& child : children) {
        child->setParentNode(this);
    }
}

void Node::setChildren(std::vector<Node*> children) {
    this->children = children;
    noOfChildNodes = static_cast<int>(children.size());
    setChildrensParent(this->children);
}

Node::Node(std::string nodeContent, std::vector<Node*> children) {
    parentNode = nullptr;
    this->nodeContent = nodeContent;
    this->helpMessage = "";
    this->isLeaf = false;
    setChildren(children);
}

Node::Node(std::string nodeContent, std::string helpMessage, std::vector<Node*> children) {
    this->isLeaf = false;
    this->nodeContent = nodeContent;
    this->helpMessage = helpMessage;
    setChildren(children);
}

Node::Node(std::string nodeContent, RunnableFunction* methodToCall, std::string helpMessage) {
    this->isLeaf = true;
    this->nodeContent = nodeContent;
    this->methodToCall = methodToCall;
    this->helpMessage = helpMessage;
    this->noOfChildNodes = 0;
}

Node::~Node() {
    for (Node* child : children) {
        delete child;
    }
}

std::string Node::getHelpMessage() { return helpMessage; }
std::string Node::getNodeContent() { return nodeContent; }
int Node::getNoOfChildNodes() { return noOfChildNodes; }
bool Node::isLeafNode() { return isLeaf; }
Node* Node::getParentNode() { return parentNode; }
void Node::setParentNode(Node* parentNode) { this->parentNode = parentNode; }
std::vector<Node*> Node::getChildren() { return children; }

// Walk up to the local tree's root instead of using a global static pointer
Node* Node::getRootNode() {
    Node* curr = this;
    while (curr->parentNode != nullptr) {
        curr = curr->parentNode;
    }
    return curr;
}

void Node::executeMethodToCall() {
    if (methodToCall) methodToCall();
}

Menu::Menu(std::string exitOptionName, std::string exitOptionHelpMessage) {
    this->exitOptionName = exitOptionName;
    this->exitOptionHelpMessage = exitOptionHelpMessage;
    this->shouldAbortMenu = false;
}

Menu::~Menu() {
    if (currentNode) {
        delete currentNode->getRootNode();
    }
}

void Menu::printHelp() {
    std::vector<Node*> nodeChildren = currentNode->getChildren();
    std::cout << "============= Help message =============" << std::endl;
    for (size_t i = 0; i < nodeChildren.size(); i++) {
        std::cout << (i + 1) << ". " << nodeChildren.at(i)->getNodeContent()
                  << " - " << nodeChildren.at(i)->getHelpMessage() << std::endl;
    }
    std::cout << (nodeChildren.size() + 1) << ". Help - Print this help message." << std::endl;
    if (currentNode->getParentNode() != nullptr) {
        std::cout << (nodeChildren.size() + 2) << ". Back - Climb up one level." << std::endl;
        std::cout << (nodeChildren.size() + 3) << ". Main Menu - Navigate to the main menu." << std::endl;
    }
    std::cout << "0. " + exitOptionName + " - " + exitOptionHelpMessage + "." << std::endl;
    continueWait();
}

void Menu::continueWait() {
    std::cout << "\nPress Enter to continue...";
    std::cin.get();
}

void Menu::abortMenu() {
    shouldAbortMenu = true;
}

void Menu::printDecorated(std::string str) {
    std::cout << "======== " << str << " ========" << std::endl;
}

void Menu::display() {
    if (!entryCheckMethod()) {
        return;
    }
    do {
        std::cout << "\n";
        std::cout << "============= " << currentNode->getNodeContent() << " =============" << std::endl;
        std::vector<Node*> currentNodeChildren = currentNode->getChildren();
        for (int i = 0; i < currentNode->getNoOfChildNodes(); i++) {
            std::cout << (i + 1) << ". " << currentNodeChildren.at(i)->getNodeContent() << std::endl;
        }
        std::cout << (currentNodeChildren.size() + 1) << ". Help" << std::endl;
        if (currentNode->getParentNode() != nullptr) {
            std::cout << (currentNodeChildren.size() + 2) << ". Back" << std::endl;
            std::cout << (currentNodeChildren.size() + 3) << ". Main Menu" << std::endl;
        }
        std::cout << "0. " << exitOptionName << std::endl;

        int userChoice;
        while (!(std::cin >> userChoice)) {
            std::cout << "Invalid type. Try again: ";
            std::cin.clear();
            std::cin.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
        }
        // Flush trailing newline so leaf actions using std::getline work cleanly
        std::cin.ignore(std::numeric_limits<std::streamsize>::max(), '\n');

        int childCount = static_cast<int>(currentNodeChildren.size());

        if (userChoice == 0) {
            exitMethod();
            break;
        }
        if (userChoice == childCount + 1) {
            printHelp();
            continue;
        }
        if (currentNode->getParentNode() != nullptr) {
            if (userChoice == childCount + 2) {
                currentNode = currentNode->getParentNode();
                continue;
            }
            if (userChoice == childCount + 3) {
                currentNode = currentNode->getRootNode();
                continue;
            }
        }
        if (userChoice < 1 || userChoice > childCount) {
            std::cout << "Invalid Input." << std::endl;
            continue;
        }

        currentNode = currentNodeChildren[userChoice - 1];

        if (currentNode->isLeafNode()) {
            currentNode->executeMethodToCall();
            continueWait();
            currentNode = currentNode->getParentNode();
        }

    } while (!shouldAbortMenu);
}
